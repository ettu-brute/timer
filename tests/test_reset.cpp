// test_reset.cpp — reset changes interval and restarts countdown
#include "../include/timer.hpp"
#include <cassert>
#include <atomic>
#include <cstdio>

using namespace std::chrono_literals;
using namespace ettu;

int main() 
{
    Timer timer;

    // reset on non-existent id returns false
    assert(!timer.reset(9999, 100ms));

    std::atomic<int> count{0};
    auto t0 = std::chrono::steady_clock::now();

    // repeat at 500ms — but we reset to 100ms immediately
    TimerId t = timer.repeat(500ms, [&] { count++; });
    std::this_thread::sleep_for(10ms);
    bool ok = timer.reset(t, 100ms);
    assert(ok && "reset must return true for active id");

    // After reset, should fire ~3 times in 350ms (3 × 100ms)
    std::this_thread::sleep_for(350ms);
    timer.cancel(t);

    int c = count.load();
    printf("[test_reset] fires after reset in 350ms: %d\n", c);
    assert(c >= 3 && c <= 4 && "reset interval not applied correctly");

    puts("[test_reset] PASS");
    return 0;
}
