#ifndef SCHEDULEDEXECUTOR_H
#define SCHEDULEDEXECUTOR_H

#include <windows.h>
#include <functional>
#include <thread>
#include <vector>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <memory>
#include <chrono>

// 任务类型定义 - 回调函数接收任务ID作为第一个参数
using TaskCallback = std::function<void(uint64_t)>;

// 任务结构
struct ScheduledTask {
    TaskCallback callback;
    std::chrono::steady_clock::time_point executeTime;
    double periodMs;  // 周期（毫秒），如果>0表示周期性任务，使用 double 以支持亚毫秒精度
    bool isCancelled;
    uint64_t taskId;

    bool operator>(const ScheduledTask& other) const {
        return executeTime > other.executeTime;
    }
};

class ScheduledExecutor {
public:
    explicit ScheduledExecutor(int threadPoolSize = 4);
    ~ScheduledExecutor();

    // 初始化和清理
    bool initialize();
    void shutdown();
    bool isShutdown() const;

    // 延迟执行任务（支持浮点数毫秒，如 1.5ms）
    uint64_t schedule(TaskCallback callback, double delayMillis);

    // 周期性执行任务（支持浮点数毫秒）
    uint64_t scheduleAtFixedRate(TaskCallback callback, double initialDelayMillis, double periodMillis);

    // 取消任务
    bool cancelTask(uint64_t taskId);

    // 获取线程池大小
    int getThreadPoolSize() const;

    // 获取待执行任务数量
    size_t getPendingTaskCount() const;

private:
    int threadPoolSize_;
    std::vector<std::thread> workers_;
    std::priority_queue<ScheduledTask, std::vector<ScheduledTask>, std::greater<>> taskQueue_;
    mutable std::mutex queueMutex_;
    std::condition_variable condition_;
    std::atomic<bool> shutdown_;
    std::atomic<uint64_t> nextTaskId_;

    void workerThread();
};

#endif // SCHEDULEDEXECUTOR_H

