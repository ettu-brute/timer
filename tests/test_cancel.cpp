// test_cancel.cpp — cancel prevents callback; cancel on invalid id is no-op
#include "../include/timer.hpp"
#include <cassert>
#include <atomic>
#include <cstdio>

using namespace std::chrono_literals;
using namespace ettu;

int main()
{
    Timer timer;

    // cancel before fire
    std::atomic<int> count{0};
    TimerId t1 = timer.once(100ms, [&] { count++; });
    timer.cancel(t1);
    std::this_thread::sleep_for(200ms);
    assert(count.load() == 0 && "cancelled task must not fire");

    // cancel on id 0 — no crash
    timer.cancel(0);

    // cancel on already-cancelled — no crash
    timer.cancel(t1);

    // is_active should be false after cancel
    assert(!timer.is_active(t1));
    assert(!timer.is_active(0));

    puts("[test_cancel] PASS");
    return 0;
}
