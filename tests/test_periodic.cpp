// test_periodic.cpp — repeat(50ms) × 20, cumulative drift < 10ms
#include "../include/timer.hpp"
#include <cassert>
#include <atomic>
#include <vector>
#include <cstdio>

using namespace std::chrono_literals;
using namespace ettu;

int main()
{
    Timer timer;
    std::vector<std::chrono::steady_clock::time_point> times;
    std::mutex mtx;
    std::atomic<int> count{0};

    auto t0 = std::chrono::steady_clock::now();
    TimerId t = timer.repeat(50ms, [&] {
        std::lock_guard<std::mutex> lk(mtx);
        times.push_back(std::chrono::steady_clock::now());
        count++;
    });

    while (count.load() < 20)
    {
        std::this_thread::sleep_for(5ms);
    }
    timer.cancel(t);

    // Check cumulative drift: 20th tick should be near t0 + 20*50ms
    auto expected = t0 + 20 * 50ms;
    auto actual   = times[19];
    auto drift_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        actual - expected).count();
    printf("[test_periodic] cumulative drift after 20 ticks = %lldms\n", (long long)drift_ms);
    assert(drift_ms >= -1 && drift_ms <= 10 && "repeat drift too large");
    puts("[test_periodic] PASS");
    return 0;
}
