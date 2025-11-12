#include "PrecisionSleep.h"
#include <windows.h>
#include <mmsystem.h>
#include <iostream>
#include <cmath>
#include <intrin.h>
#include <mutex>
#include <cstdlib>

#pragma comment(lib, "winmm.lib")

#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002

bool PrecisionSleep::systemTimerInitialized = false;
bool PrecisionSleep::processPrioritySet = false;
int64_t PrecisionSleep::performanceFrequency = 0;
bool PrecisionSleep::globalInitialized = false;

thread_local HANDLE PrecisionSleep::threadTimerHandle = nullptr;
thread_local bool PrecisionSleep::threadPrioritySet = false;
thread_local bool PrecisionSleep::cpuAffinitySet = false;

static std::mutex initMutex;  // 用于线程安全的初始化

void PrecisionSleep::initializeSystemTimer() {
    if (!systemTimerInitialized) {
        MMRESULT result = timeBeginPeriod(1);
        if (result == TIMERR_NOERROR) {
            systemTimerInitialized = true;
            // std::cout << "System timer precision set to 1ms" << std::endl;
        } else {
            std::cerr << "Warning: Cannot set system timer precision" << std::endl;
        }
    }
}

void PrecisionSleep::elevateProcessPriority() {
    if (!processPrioritySet) {
        HANDLE processHandle = GetCurrentProcess();
        BOOL success = SetPriorityClass(processHandle, HIGH_PRIORITY_CLASS);
        if (success) {
            processPrioritySet = true;
            // std::cout << "Process priority elevated" << std::endl;
        } else {
            std::cerr << "Warning: Cannot elevate process priority" << std::endl;
        }
    }
}

void PrecisionSleep::initializePerformanceFrequency() {
    LARGE_INTEGER frequency;
    if (QueryPerformanceFrequency(&frequency)) {
        performanceFrequency = frequency.QuadPart;
        // std::cout << "Performance counter frequency: " << performanceFrequency << " Hz" << std::endl;
    } else {
        std::cerr << "Error: Cannot query performance frequency" << std::endl;
    }
}

void PrecisionSleep::ensureGlobalInitialized() {
    if (!globalInitialized) {
        std::lock_guard<std::mutex> lock(initMutex);
        if (!globalInitialized) {  // Double-check
            initialize();
            // 注册自动清理函数，程序退出时自动调用
            std::atexit([]() {
                PrecisionSleep::cleanup();
            });
        }
    }
}

bool PrecisionSleep::initialize() {
    initializeSystemTimer();
    elevateProcessPriority();
    initializePerformanceFrequency();
    globalInitialized = true;
    return performanceFrequency != 0;
}

bool PrecisionSleep::ensureThreadInitialized() {
    if (!threadPrioritySet) {
        HANDLE threadHandle = GetCurrentThread();
        BOOL success = SetThreadPriority(threadHandle, THREAD_PRIORITY_TIME_CRITICAL);
        if (success) {
            threadPrioritySet = true;
        } else {
            std::cerr << "Warning: Cannot elevate thread priority" << std::endl;
        }
    }

    if (threadTimerHandle == nullptr || threadTimerHandle == INVALID_HANDLE_VALUE) {
        threadTimerHandle = CreateWaitableTimerExW(
            nullptr,
            nullptr,
            CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
            TIMER_ALL_ACCESS
        );

        if (threadTimerHandle == nullptr || threadTimerHandle == INVALID_HANDLE_VALUE) {
            std::cerr << "Error: Cannot create high-resolution timer, error code: " << GetLastError() << std::endl;
            return false;
        }
    }

    return true;
}

bool PrecisionSleep::sleep(double milliseconds) {
    // 自动初始化
    ensureGlobalInitialized();

    if (milliseconds < 0) {
        std::cerr << "Error: Sleep time cannot be negative: " << milliseconds << std::endl;
        return false;
    }

    if (milliseconds == 0) {
        return true;
    }

    if (performanceFrequency == 0) {
        std::cerr << "Error: Performance frequency not initialized" << std::endl;
        return false;
    }

    if (!ensureThreadInitialized()) {
        return false;
    }

    LARGE_INTEGER startCounter;
    if (!QueryPerformanceCounter(&startCounter)) {
        std::cerr << "Error: Cannot query performance counter" << std::endl;
        return false;
    }
    int64_t startTicks = startCounter.QuadPart;

    int64_t targetTicks = startTicks + static_cast<int64_t>(milliseconds * performanceFrequency / 1000.0);

    // 混合策略：小于1ms完全自旋，大于等于1ms使用系统等待+自旋
    if (milliseconds < 1.0) {
        // 小于1ms，纯自旋
    } else {
        // 大于等于1ms，先进行系统等待
        // 我们等待 N-1 ms，然后为最后一个ms自旋，以获得更高精度
        double waitTimeMs = milliseconds - 1.0;
        if (waitTimeMs > 0) {
            LARGE_INTEGER dueTime;
            // dueTime为负值，表示相对时间，单位为100纳秒
            dueTime.QuadPart = -static_cast<int64_t>(waitTimeMs * 10000.0);

            if (!SetWaitableTimer(threadTimerHandle, &dueTime, 0, nullptr, nullptr, FALSE)) {
                std::cerr << "Error: SetWaitableTimer failed with code " << GetLastError() << std::endl;
            } else {
                // 等待定时器触发
                WaitForSingleObject(threadTimerHandle, INFINITE);
            }
        }
    }

    // 自旋等待直到精确的目标时间
    LARGE_INTEGER currentCounter;
    while (true) {
        if (!QueryPerformanceCounter(&currentCounter)) {
            return false; // 无法获取计数器，直接返回
        }
        if (currentCounter.QuadPart >= targetTicks) {
            break;
        }
        // 纯自旋，不再使用 _mm_pause()
    }

    return true;
}

void PrecisionSleep::cleanupThread() {
    if (threadTimerHandle != nullptr && threadTimerHandle != INVALID_HANDLE_VALUE) {
        CloseHandle(threadTimerHandle);
        threadTimerHandle = nullptr;
    }
    threadPrioritySet = false;
    cpuAffinitySet = false;
}

void PrecisionSleep::cleanup() {
    cleanupThread();

    if (systemTimerInitialized) {
        timeEndPeriod(1);
        systemTimerInitialized = false;
        std::cout << "System timer precision restored" << std::endl;
    }
}

