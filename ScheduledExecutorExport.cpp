#include "ScheduledExecutorExport.h"
#include "ScheduledExecutor.h"
#include <map>
#include <mutex>

// 用于存储用户数据和回调的结构
struct CallbackData {
    TaskCallbackFunc callback;
    void* userData;

    void execute(uint64_t taskId) {
        if (callback) {
            callback(taskId, userData);
        }
    }
};

extern "C" {

SCHEDULEDEXECUTOR_API void* ScheduledExecutor_create(int threadPoolSize) {
    try {
        return new ScheduledExecutor(threadPoolSize);
    } catch (...) {
        return nullptr;
    }
}

SCHEDULEDEXECUTOR_API bool ScheduledExecutor_initialize(void* executor) {
    if (!executor) return false;
    try {
        return static_cast<ScheduledExecutor*>(executor)->initialize();
    } catch (...) {
        return false;
    }
}

SCHEDULEDEXECUTOR_API void ScheduledExecutor_shutdown(void* executor) {
    if (!executor) return;
    try {
        static_cast<ScheduledExecutor*>(executor)->shutdown();
    } catch (...) {
        // Ignore exceptions during shutdown
    }
}

SCHEDULEDEXECUTOR_API void ScheduledExecutor_destroy(void* executor) {
    if (!executor) return;
    try {
        delete static_cast<ScheduledExecutor*>(executor);
    } catch (...) {
        // Ignore exceptions during destruction
    }
}

SCHEDULEDEXECUTOR_API bool ScheduledExecutor_isShutdown(void* executor) {
    if (!executor) return true;
    try {
        return static_cast<ScheduledExecutor*>(executor)->isShutdown();
    } catch (...) {
        return true;
    }
}

SCHEDULEDEXECUTOR_API unsigned long long ScheduledExecutor_schedule(
    void* executor,
    TaskCallbackFunc callback,
    void* userData,
    double delayMillis
) {
    if (!executor || !callback) return 0;

    try {
        // 创建一个shared_ptr来管理CallbackData的生命周期
        auto callbackData = std::make_shared<CallbackData>();
        callbackData->callback = callback;
        callbackData->userData = userData;

        // 使用lambda捕获shared_ptr，回调时传入任务ID
        auto task = [callbackData](uint64_t taskId) {
            callbackData->execute(taskId);
        };

        return static_cast<ScheduledExecutor*>(executor)->schedule(task, delayMillis);
    } catch (...) {
        return 0;
    }
}

SCHEDULEDEXECUTOR_API unsigned long long ScheduledExecutor_scheduleAtFixedRate(
    void* executor,
    TaskCallbackFunc callback,
    void* userData,
    double initialDelayMillis,
    double periodMillis
) {
    if (!executor || !callback) return 0;

    try {
        // 创建一个shared_ptr来管理CallbackData的生命周期
        auto callbackData = std::make_shared<CallbackData>();
        callbackData->callback = callback;
        callbackData->userData = userData;

        // 使用lambda捕获shared_ptr，回调时传入任务ID
        auto task = [callbackData](uint64_t taskId) {
            callbackData->execute(taskId);
        };

        return static_cast<ScheduledExecutor*>(executor)->scheduleAtFixedRate(
            task, initialDelayMillis, periodMillis
        );
    } catch (...) {
        return 0;
    }
}

SCHEDULEDEXECUTOR_API bool ScheduledExecutor_cancelTask(void* executor, unsigned long long taskId) {
    if (!executor) return false;
    try {
        return static_cast<ScheduledExecutor*>(executor)->cancelTask(taskId);
    } catch (...) {
        return false;
    }
}

SCHEDULEDEXECUTOR_API int ScheduledExecutor_getThreadPoolSize(void* executor) {
    if (!executor) return 0;
    try {
        return static_cast<ScheduledExecutor*>(executor)->getThreadPoolSize();
    } catch (...) {
        return 0;
    }
}

SCHEDULEDEXECUTOR_API unsigned long long ScheduledExecutor_getPendingTaskCount(void* executor) {
    if (!executor) return 0;
    try {
        return static_cast<ScheduledExecutor*>(executor)->getPendingTaskCount();
    } catch (...) {
        return 0;
    }
}

}

