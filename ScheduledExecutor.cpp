#include "ScheduledExecutor.h"
#include "PrecisionSleep.h"
#include <iostream>

ScheduledExecutor::ScheduledExecutor(int threadPoolSize)
    : threadPoolSize_(threadPoolSize), shutdown_(false), nextTaskId_(1) {
}

ScheduledExecutor::~ScheduledExecutor() {
    shutdown();
}

bool ScheduledExecutor::initialize() {
    if (!workers_.empty()) {
        return true;  // 已经初始化
    }

    // 初始化精确睡眠
    PrecisionSleep::initialize();

    // 创建工作线程
    try {
        for (int i = 0; i < threadPoolSize_; ++i) {
            workers_.emplace_back(&ScheduledExecutor::workerThread, this);
        }
        return true;
    } catch (const std::exception& e) {
        std::cerr << "Failed to initialize ScheduledExecutor: " << e.what() << std::endl;
        shutdown();
        return false;
    }
}

void ScheduledExecutor::shutdown() {
    if (shutdown_.exchange(true)) {
        return;  // 已经关闭
    }

    // 通知所有工作线程
    condition_.notify_all();

    // 等待所有工作线程结束
    for (auto& worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }

    workers_.clear();

    // 清理精确睡眠
    PrecisionSleep::cleanup();
}

bool ScheduledExecutor::isShutdown() const {
    return shutdown_.load();
}

uint64_t ScheduledExecutor::schedule(TaskCallback callback, double delayMillis) {
    if (shutdown_.load() || !callback) {
        return 0;
    }

    ScheduledTask task;
    task.callback = std::move(callback);
    // 使用微秒精度计算执行时间，支持浮点数毫秒（如 1.5ms）
    auto delayMicros = static_cast<long long>(delayMillis * 1000.0);
    task.executeTime = std::chrono::steady_clock::now() + std::chrono::microseconds(delayMicros);
    task.periodMs = 0.0;  // 非周期任务
    task.isCancelled = false;
    task.taskId = nextTaskId_.fetch_add(1);

    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        taskQueue_.push(task);
    }

    condition_.notify_one();
    return task.taskId;
}

uint64_t ScheduledExecutor::scheduleAtFixedRate(TaskCallback callback, double initialDelayMillis, double periodMillis) {
    if (shutdown_.load() || !callback || periodMillis <= 0.0) {
        return 0;
    }

    ScheduledTask task;
    task.callback = std::move(callback);
    // 使用微秒精度计算执行时间，支持浮点数毫秒（如 1.5ms）
    auto delayMicros = static_cast<long long>(initialDelayMillis * 1000.0);
    task.executeTime = std::chrono::steady_clock::now() + std::chrono::microseconds(delayMicros);
    task.periodMs = periodMillis;  // 保存浮点数周期
    task.isCancelled = false;
    task.taskId = nextTaskId_.fetch_add(1);

    {
        std::lock_guard lock(queueMutex_);
        taskQueue_.push(task);
    }

    condition_.notify_one();
    return task.taskId;
}

bool ScheduledExecutor::cancelTask(uint64_t taskId) {
    std::lock_guard<std::mutex> lock(queueMutex_);

    // 创建一个临时队列来标记任务为已取消
    std::vector<ScheduledTask> tasks;
    bool found = false;

    while (!taskQueue_.empty()) {
        ScheduledTask task = taskQueue_.top();
        taskQueue_.pop();

        if (task.taskId == taskId) {
            task.isCancelled = true;
            found = true;
        }

        tasks.push_back(task);
    }

    // 重新放回队列
    for (auto& task : tasks) {
        taskQueue_.push(task);
    }

    return found;
}

int ScheduledExecutor::getThreadPoolSize() const {
    return threadPoolSize_;
}

size_t ScheduledExecutor::getPendingTaskCount() const {
    std::lock_guard<std::mutex> lock(queueMutex_);
    return taskQueue_.size();
}

void ScheduledExecutor::workerThread() {
    // 初始化当前线程的高精度定时器
    PrecisionSleep::ensureThreadInitialized();

    while (!shutdown_.load()) {
        std::unique_lock<std::mutex> lock(queueMutex_);

        // 等待任务或关闭信号
        if (taskQueue_.empty()) {
            condition_.wait(lock, [this] {
                return shutdown_.load() || !taskQueue_.empty();
            });

            if (shutdown_.load()) {
                break;
            }
        }

        if (taskQueue_.empty()) {
            continue;
        }

        // 获取最早要执行的任务
        ScheduledTask task = taskQueue_.top();

        auto now = std::chrono::steady_clock::now();

        if (task.executeTime > now) {
            // 任务还没到执行时间，使用 PrecisionSleep 进行高精度等待
            auto waitTime = std::chrono::duration_cast<std::chrono::microseconds>(task.executeTime - now).count();
            double waitTimeMs = waitTime / 1000.0;

            // 如果等待时间过短或为负，立即执行
            if (waitTimeMs <= 0.0) {
                continue;
            }

            // 释放锁，允许其他线程操作队列
            lock.unlock();

            // 直接使用 PrecisionSleep 等待完整时间
            // 不分段检查，避免频繁的锁竞争
            PrecisionSleep::sleep(waitTimeMs);

            continue;
        }

        // 时间到了，取出任务
        taskQueue_.pop();

        // 如果任务已取消，跳过
        if (task.isCancelled) {
            continue;
        }

        // 如果是周期性任务，立即重新加入队列（减少延迟）
        if (task.periodMs > 0.0) {
            ScheduledTask nextTask = task;
            // 使用原始的执行时间加上周期，而不是当前时间，避免累积误差
            // 使用微秒精度计算，支持浮点数周期
            auto periodMicros = static_cast<long long>(task.periodMs * 1000.0);
            nextTask.executeTime = task.executeTime + std::chrono::microseconds(periodMicros);
            taskQueue_.push(nextTask);
            // 通知其他线程可能有新的最早任务
            condition_.notify_one();
        }

        // 释放锁并执行任务
        lock.unlock();

        try {
            task.callback(task.taskId);  // 传入任务ID作为参数
        } catch (const std::exception& e) {
            std::cerr << "Exception in scheduled task: " << e.what() << std::endl;
        } catch (...) {
            std::cerr << "Unknown exception in scheduled task" << std::endl;
        }
    }

    // 清理当前线程
    PrecisionSleep::cleanupThread();
}

