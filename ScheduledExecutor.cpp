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

    // 批量处理配置：单线程和多线程使用不同的窗口大小
    const bool isSingleThreaded = (threadPoolSize_ == 1);
    // 单线程：100us窗口，多线程：50us窗口（避免一个线程拿走太多任务）
    const long long batchWindowUs = isSingleThreaded ? 150 : 100;
    // 多线程场景下每次最多取的任务数（避免饥饿）
    const size_t maxBatchSize = isSingleThreaded ? SIZE_MAX : 10;

    while (!shutdown_.load()) {
        std::unique_lock<std::mutex> lock(queueMutex_);

        // 等待直到有任务或收到关闭信号
        condition_.wait(lock, [this] {
            return shutdown_.load() || !taskQueue_.empty();
        });

        if (shutdown_.load()) {
            break;
        }

        // 再次检查队列，因为可能是被唤醒但没有任务
        if (taskQueue_.empty()) {
            continue;
        }

        // 查看最早的任务，但不取出
        ScheduledTask task = taskQueue_.top();
        auto now = std::chrono::steady_clock::now();

        if (task.executeTime > now) {
            // 任务还没到执行时间，计算剩余时间
            auto waitTime = std::chrono::duration_cast<std::chrono::microseconds>(task.executeTime - now);

            // 如果剩余时间小于 ~200us，则不再调用 PrecisionSleep，直接进入下一轮循环，让精确自旋来完成
            if (waitTime.count() > 200) {
                lock.unlock();
                PrecisionSleep::sleep(waitTime.count() / 1000.0);
                // 等待结束后，重新循环以重新获取锁和验证任务
                continue;
            }
        }

        // 再取一次当前时间，防止上面的逻辑导致过多延迟
        now = std::chrono::steady_clock::now();
        if (task.executeTime > now) {
            // 仍未到执行时间，继续下一轮
            continue;
        }

        // 批量取出时间相近的到期任务（单线程和多线程都启用）
        std::vector<ScheduledTask> dueTasks;
        auto batchThreshold = now + std::chrono::microseconds(batchWindowUs);

        while (!taskQueue_.empty() && dueTasks.size() < maxBatchSize) {
            const auto& t = taskQueue_.top();
            // 只取已经到期且在时间窗口内的任务
            if (t.executeTime > batchThreshold) {
                break;
            }
            dueTasks.push_back(t);
            taskQueue_.pop();
        }

        // 如果成功取到了任务，在多线程场景下通知其他线程可能有更多任务
        if (!isSingleThreaded && !taskQueue_.empty()) {
            condition_.notify_one();
        }

        // 释放锁并批量执行任务
        lock.unlock();

        for (auto& dueTask : dueTasks) {
            // 如果任务已取消，则跳过
            if (dueTask.isCancelled) {
                continue;
            }

            try {
                dueTask.callback(dueTask.taskId);  // 传入任务ID作为参数
            } catch (const std::exception& e) {
                std::cerr << "Exception in scheduled task: " << e.what() << std::endl;
            } catch (...) {
                std::cerr << "Unknown exception in scheduled task" << std::endl;
            }

            // 任务执行后，如果是周期性任务，则重新计算并入队
            if (dueTask.periodMs > 0.0 && !dueTask.isCancelled) {
                ScheduledTask nextTask = dueTask;
                auto periodMicros = static_cast<long long>(dueTask.periodMs * 1000.0);
                // 关键：下一次执行时间基于上一次的理论执行时间计算，避免误差累积
                nextTask.executeTime = dueTask.executeTime + std::chrono::microseconds(periodMicros);

                std::lock_guard<std::mutex> relock(queueMutex_);
                taskQueue_.push(nextTask);
                condition_.notify_one();
            }
        }
    }

    // 清理当前线程
    PrecisionSleep::cleanupThread();
}
