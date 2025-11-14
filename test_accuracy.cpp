#include "ScheduledExecutor.h"
#include <iostream>
#include <vector>
#include <numeric>
#include <cmath>
#include <iomanip>
#include <mutex>
#include <algorithm>
#include <map>

// 测试参数
const int NUM_TASKS = 100; // 要创建的任务数量
const double BASE_PERIOD_MS = 10.0; // 基础周期（毫秒）
const double PERIOD_INCREMENT_MS = 1.0; // 周期增量（毫秒）
const int TEST_DURATION_SECONDS = 30; // 测试持续时间（秒）

// 用于存储每个任务的统计数据
struct TaskStats {
    uint64_t taskId;
    double expectedPeriodMs;
    std::vector<std::chrono::steady_clock::time_point> executionTimes;
};

// 存储所有任务统计信息的map和互斥锁
std::map<uint64_t, TaskStats> allTaskStats;
std::mutex statsMutex;

// 任务回调函数
void taskCallback(uint64_t taskId) {
    auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(statsMutex);
    auto it = allTaskStats.find(taskId);
    if (it != allTaskStats.end()) {
        it->second.executionTimes.push_back(now);
    }
}

int main() {
    std::cout << "Starting high-precision scheduler accuracy test..." << std::endl;
    std::cout << "Test Configuration: " << NUM_TASKS << " tasks, Base Period: " << BASE_PERIOD_MS << "ms, Period Increment: " << PERIOD_INCREMENT_MS << "ms" << std::endl;
    std::cout << "Test will run for " << TEST_DURATION_SECONDS << " seconds." << std::endl;
    std::cout << "--------------------------------------------------" << std::endl;

    // 1. Initialize scheduler
    ScheduledExecutor executor(4); // Use 8 worker threads
    if (!executor.initialize()) {
        std::cerr << "Scheduler initialization failed!" << std::endl;
        return 1;
    }

    // 2. Prepare and schedule tasks with staggered initial delays
    {
        std::lock_guard<std::mutex> lock(statsMutex);
        for (int i = 0; i < NUM_TASKS; ++i) {
            double period = BASE_PERIOD_MS + i * PERIOD_INCREMENT_MS;
            // 错峰策略：根据任务序号分配初始延迟，避免所有任务同时到期
            // 使用任务序号对周期取模，确保任务均匀分布在一个周期内
            double initialDelay = (i * BASE_PERIOD_MS / static_cast<double>(NUM_TASKS));
            uint64_t taskId = executor.scheduleAtFixedRate(taskCallback, initialDelay, period);
            if (taskId > 0) {
                allTaskStats[taskId] = {taskId, period, {}};
            } else {
                std::cerr << "Failed to schedule task " << i << std::endl;
            }
        }
    }

    // 3. Wait for the test to complete
    std::this_thread::sleep_for(std::chrono::seconds(TEST_DURATION_SECONDS));

    // 4. Shutdown scheduler
    std::cout << "Test duration reached. Shutting down scheduler..." << std::endl;
    executor.shutdown();
    std::cout << "Scheduler shut down." << std::endl;
    std::cout << "--------------------------------------------------" << std::endl;
    std::cout << "Analyzing test results..." << std::endl;

    // 5. Analyze and print results
    std::vector<double> allDeviations;

    // Header
    std::cout << std::fixed << std::setprecision(3);
    std::cout << std::setw(10) << "TaskID"
              << std::setw(18) << "Expected(ms)"
              << std::setw(15) << "Average(ms)"
              << std::setw(12) << "Min(ms)"
              << std::setw(12) << "Max(ms)"
              << std::setw(15) << "Jitter(SD,ms)"
              << std::setw(10) << "Count" << std::endl;
    std::cout << std::string(95, '-') << std::endl;

    for (const auto& pair : allTaskStats) {
        const auto& stats = pair.second;
        if (stats.executionTimes.size() < 2) {
            continue;
        }

        std::vector<double> actualPeriods;
        for (size_t j = 1; j < stats.executionTimes.size(); ++j) {
            double period = std::chrono::duration<double, std::milli>(stats.executionTimes[j] - stats.executionTimes[j - 1]).count();
            actualPeriods.push_back(period);
        }

        if (actualPeriods.empty()) continue;

        double sum = std::accumulate(actualPeriods.begin(), actualPeriods.end(), 0.0);
        double mean = sum / actualPeriods.size();
        double min = *std::min_element(actualPeriods.begin(), actualPeriods.end());
        double max = *std::max_element(actualPeriods.begin(), actualPeriods.end());

        double sq_sum = std::inner_product(actualPeriods.begin(), actualPeriods.end(), actualPeriods.begin(), 0.0);
        double stdev = std::sqrt(sq_sum / actualPeriods.size() - mean * mean);

        allDeviations.push_back(stdev);

        std::cout << std::setw(10) << stats.taskId
                  << std::setw(15) << stats.expectedPeriodMs
                  << std::setw(15) << mean
                  << std::setw(15) << min
                  << std::setw(15) << max
                  << std::setw(15) << stdev
                  << std::setw(10) << stats.executionTimes.size() << std::endl;
    }

    std::cout << std::string(95, '-') << std::endl;

    if (!allDeviations.empty()) {
        double total_stdev = std::accumulate(allDeviations.begin(), allDeviations.end(), 0.0);
        double avg_stdev = total_stdev / allDeviations.size();
        std::cout << "Average Jitter (Standard Deviation) for all tasks: " << avg_stdev << " ms" << std::endl;
    }

    std::cout << "Test analysis complete." << std::endl;

    return 0;
}

