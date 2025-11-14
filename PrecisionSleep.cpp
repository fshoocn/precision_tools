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

    // 自适应混合策略：短时间纯自旋，长时间采用“系统等待 + 最后自旋”两段式
    if (milliseconds < 0.8) {
        // 小于 ~0.8ms，纯自旋
    } else {
        // 根据总等待时间自适应自旋窗口，避免长时间自旋占用过多 CPU
        double spinWindowMs;
        if (milliseconds <= 5.0) {
            spinWindowMs = 0.8;   // 短周期任务，保留较大的自旋窗口
        } else if (milliseconds <= 20.0) {
            spinWindowMs = 0.5;   // 中等周期
        } else {
            spinWindowMs = 0.3;   // 长周期，减少自旋占比
        }

        double firstWaitMs = milliseconds - spinWindowMs;
        if (firstWaitMs > 0.0) {
            LARGE_INTEGER dueTime;
            dueTime.QuadPart = -static_cast<int64_t>(firstWaitMs * 10000.0); // 100ns 单位

            if (!SetWaitableTimer(threadTimerHandle, &dueTime, 0, nullptr, nullptr, FALSE)) {
                std::cerr << "Error: SetWaitableTimer failed with code " << GetLastError() << std::endl;
            } else {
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
        _mm_pause(); // 使用 _mm_pause() 提高自旋等待效率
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

