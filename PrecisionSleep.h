#ifndef PRECISIONSLEEP_H
#define PRECISIONSLEEP_H

#include <windows.h>
#include <cstdint>

class PrecisionSleep {
public:
    static bool initialize();  // 可选调用，用于预初始化
    static void cleanup();
    static bool sleep(double milliseconds);
    static bool ensureThreadInitialized();
    static void cleanupThread();

private:
    PrecisionSleep() = delete;

    static bool systemTimerInitialized;
    static bool processPrioritySet;
    static int64_t performanceFrequency;
    static bool globalInitialized;  // 新增：标记全局是否已初始化

    static thread_local HANDLE threadTimerHandle;
    static thread_local bool threadPrioritySet;
    static thread_local bool cpuAffinitySet;

    static void initializeSystemTimer();
    static void elevateProcessPriority();
    static void initializePerformanceFrequency();
    static void ensureGlobalInitialized();  // 新增：确保全局已初始化
};

#endif
