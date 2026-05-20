// test_precision.cpp — measure P50/P99 latency over 1000 firings
#include "../include/timer.hpp"
#include <cassert>
#include <atomic>
#include <vector>
#include <algorithm>
#include <cstdio>

using namespace std::chrono_literals;
using namespace ettu;

int main()
{
    constexpr int N = 1000;
    Timer timer;
    std::vector<long long> errors;
    errors.reserve(N);
    std::mutex mtx;
    std::atomic<int> count{0};

    auto t0 = std::chrono::steady_clock::now();
    int tick = 0;

    TimerId t = timer.repeat(10ms, [&] {
        auto now = std::chrono::steady_clock::now();
        int n = ++count;
        auto expected = t0 + n * 10ms;
        auto err = std::chrono::duration_cast<std::chrono::microseconds>(now - expected).count();
        std::lock_guard<std::mutex> lk(mtx);
        errors.push_back(err);
    });

    while (count.load() < N)
    {
        std::this_thread::sleep_for(5ms);
    }
    timer.cancel(t);

    std::sort(errors.begin(), errors.end());
    auto p50  = errors[N * 50  / 100];
    auto p99  = errors[N * 99  / 100];
    auto p999 = errors[N * 999 / 1000];

    printf("[test_precision] P50=%lldus  P99=%lldus  P99.9=%lldus\n",
           (long long)p50, (long long)p99, (long long)p999);

    // Loose bound: P99 < 3ms on any platform
    assert(p99 < 3000 && "P99 latency exceeds 3ms");
    puts("[test_precision] PASS");
    return 0;
}
