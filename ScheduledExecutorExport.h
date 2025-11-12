#ifndef SCHEDULEDEXECUTOREXPORT_H
#define SCHEDULEDEXECUTOREXPORT_H

#if defined(_WIN32)
    #ifdef PRECISIONSLEEP_EXPORTS
        #define SCHEDULEDEXECUTOR_API __declspec(dllexport)
    #else
        #define SCHEDULEDEXECUTOR_API __declspec(dllimport)
    #endif
#else
    #define SCHEDULEDEXECUTOR_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

// 函数指针类型，用于回调
// 第一个参数是任务ID，第二个参数是用户自定义数据
typedef void (*TaskCallbackFunc)(unsigned long long taskId, void* userData);

// 创建线程池执行器
SCHEDULEDEXECUTOR_API void* ScheduledExecutor_create(int threadPoolSize);

// 初始化执行器
SCHEDULEDEXECUTOR_API bool ScheduledExecutor_initialize(void* executor);

// 关闭执行器
SCHEDULEDEXECUTOR_API void ScheduledExecutor_shutdown(void* executor);

// 销毁执行器
SCHEDULEDEXECUTOR_API void ScheduledExecutor_destroy(void* executor);

// 检查是否已关闭
SCHEDULEDEXECUTOR_API bool ScheduledExecutor_isShutdown(void* executor);

// 延迟执行任务（支持浮点数毫秒，如 1.5ms）
SCHEDULEDEXECUTOR_API unsigned long long ScheduledExecutor_schedule(
    void* executor,
    TaskCallbackFunc callback,
    void* userData,
    double delayMillis
);

// 周期性执行任务（支持浮点数毫秒）
SCHEDULEDEXECUTOR_API unsigned long long ScheduledExecutor_scheduleAtFixedRate(
    void* executor,
    TaskCallbackFunc callback,
    void* userData,
    double initialDelayMillis,
    double periodMillis
);

// 取消任务
SCHEDULEDEXECUTOR_API bool ScheduledExecutor_cancelTask(void* executor, unsigned long long taskId);

// 获取线程池大小
SCHEDULEDEXECUTOR_API int ScheduledExecutor_getThreadPoolSize(void* executor);

// 获取待执行任务数量
SCHEDULEDEXECUTOR_API unsigned long long ScheduledExecutor_getPendingTaskCount(void* executor);

#ifdef __cplusplus
}
#endif

#endif // SCHEDULEDEXECUTOREXPORT_H

