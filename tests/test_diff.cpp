#if WIN32
#include <windows.h>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")
#endif

#include <iostream>
#include <vector>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <iomanip>
#include <string>
#include <map>


// 使用 steady_clock 别名
using Clock = std::chrono::steady_clock;
using TimePoint = Clock::time_point;
using ms = std::chrono::milliseconds;
using us = std::chrono::microseconds;

// ========== 条件变量: std::condition_variable ==========
void testConditionVariable(int targetMs, int iterations, std::vector<long long>& diffs)
{
    std::condition_variable cv;
    std::mutex mtx;
    std::unique_lock<std::mutex> lk(mtx);

    for (int i = 0; i < iterations; ++i) 
    {
        auto start = Clock::now();

        // 实际等待
        cv.wait_for(lk, std::chrono::milliseconds(targetMs));

        auto end = Clock::now();
        auto timeUs = std::chrono::duration_cast<us>(end - start).count();
        auto diffUs = timeUs - (targetMs * 1000);
        diffs.push_back(std::abs(diffUs));

    }
}

#if WIN32 
void testWithTimeBeginPeriod(int targetMs, int iterations, std::vector<long long>& diffs)
{
    timeBeginPeriod(1);  // 提升全局时钟精度
    testConditionVariable(targetMs, iterations, diffs);
    timeEndPeriod(1);  // 恢复默认精度
}

void testMediaTime(int targetMs, int iterations, std::vector<long long>& diffs)
{
    HANDLE htimerEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!htimerEvent)
    {
        std::cout << "evet creat fail" << std::endl;
        return;
    }
    MMRESULT timeId = timeSetEvent(
        targetMs,       // 延迟时间
        1,               // 分辨率（请求1ms）
        [](UINT uID, UINT uMsg, DWORD_PTR dwUser, DWORD_PTR dw1, DWORD_PTR dw2) 
        {
            HANDLE hEvent = reinterpret_cast<HANDLE>(dwUser);
            SetEvent(hEvent);  // 触发事件
        },
        reinterpret_cast<DWORD_PTR>(htimerEvent),
        TIME_PERIODIC | TIME_CALLBACK_FUNCTION
    );

    for (int i = 0; i < iterations; ++i)
    {
        auto start = Clock::now();

        // 等待定时器事件
        WaitForSingleObject(htimerEvent, INFINITE);

        auto end = Clock::now();
       
        auto timeUs = std::chrono::duration_cast<us>(end - start).count();
        auto diffUs = timeUs - (targetMs * 1000);
        diffs.push_back(std::abs(diffUs));
    }
    CloseHandle(htimerEvent);
    timeKillEvent(timeId);
}
#endif

// 计算统计信息
void printStatistics(const std::vector<long long>& diffs, int targetMs)
{
    if (diffs.empty())
    {
        return;
    }

    long long sum = 0;
    long long maxDiff = 0;
    long long minDiff = LLONG_MAX;

    // 找到最大差和最小差。
    for (auto diff : diffs)
    {
        sum += diff;
        if (diff > maxDiff)
        {
            maxDiff = diff;
        }

        if (diff < minDiff)
        {
            minDiff = diff;
        }
    }

    double avg = static_cast<double>(sum) / diffs.size();
    std::cout << "目标: " << std::setw(3) << targetMs << "ms";
    std::cout << " | 平均误差: " << std::setw(8) << std::fixed << std::setprecision(1) << avg << " us";
    std::cout << " (" << std::setw(6) << std::setprecision(3) << avg / 1000.0 << " ms)";
    std::cout << " | 最大误差: " << std::setw(8) << maxDiff << " us";
    std::cout << " (" << std::setw(6) << std::setprecision(3) << maxDiff / 1000.0 << " ms)";
    std::cout << " | 最小误差: " << std::setw(8) << minDiff << " us";
    std::cout << " (" << std::setw(6) << std::setprecision(3) << minDiff / 1000.0 << " ms)";
    std::cout << std::endl;
}

// 测试函数指针
typedef void(*TestFunc)(int, int, std::vector<long long>&);

int main() {
    system("chcp 65001");
    std::map<std::string, TestFunc> tests
    {
        {"测试1 std::condition_variable::wait_for", &testConditionVariable},
#if WIN32
        {"测试2 timeBeginPeriod 全局精度影响对比", &testWithTimeBeginPeriod},
        {"测试3 testMediaTime Windows 媒体定时", &testMediaTime},
#endif
    };

    const int iterations = 20;
    const std::vector<int> testDurations = { 10, 50, 100, 500 };

    for (auto it : tests)
    {
        std::cout << "----------------------------------------\n";

        std::cout << it.first << "\n";

        for (int targetMs : testDurations)
        {
            std::vector<long long> diffs;
            it.second(targetMs, iterations, diffs);
            printStatistics(diffs, targetMs);
        }

        std::cout << "----------------------------------------\n";
    }
    return 0;
}