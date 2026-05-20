// test_basic.cpp — once(100ms) fires within 5ms error
#include "../include/timer.hpp"
#include <cassert>
#include <atomic>
#include <cstdio>

using namespace std::chrono_literals;
using namespace ettu;

int main()
{
    Timer timer;
    std::atomic<bool> fired{false};
    auto t0 = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point fire_time;

    timer.once(100ms, [&] {
        fire_time = std::chrono::steady_clock::now();
        fired.store(true);
    });

    while (!fired.load())
    {
        std::this_thread::sleep_for(1ms);
    }

    auto error = std::chrono::duration_cast<std::chrono::milliseconds>(
        fire_time - t0 - 100ms).count();
    printf("[test_basic] error = %lldms\n", (long long)error);
    assert(error >= -1 && error <= 5 && "once(100ms) precision failed");
    puts("[test_basic] PASS");
    return 0;
}
