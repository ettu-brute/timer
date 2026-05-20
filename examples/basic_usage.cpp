#include "../include/timer.hpp"
#include <cstdio>
#include <thread>
#include <chrono>

using namespace std::chrono_literals;
using namespace ettu;

int main() {
    Timer timer;

    // One-shot: fires once after 500ms
    TimerId t1 = timer.once(500ms, [] {
        puts("[once]  500ms fired");
    });

    // Periodic: fires every 200ms
    TimerId t2 = timer.repeat(200ms, [] {
        puts("[repeat] 200ms tick");
    });

    // Let t2 fire a couple times
    std::this_thread::sleep_for(650ms);

    // Query remaining time for t2
    auto rem = timer.remaining(t2);
    printf("[query] t2 remaining: %lldms  active: %s\n",
           (long long)rem.count(), timer.is_active(t2) ? "yes" : "no");

    // Reset t2 to 100ms interval
    timer.reset(t2, 100ms);
    puts("[reset] t2 interval changed to 100ms");

    std::this_thread::sleep_for(350ms);

    // Cancel t2
    timer.cancel(t2);
    puts("[cancel] t2 cancelled");

    // Cancel again — must be a no-op (no crash)
    timer.cancel(t2);
    puts("[cancel] t2 cancel again (no-op)");

    // One more one-shot
    TimerId t3 = timer.once(200ms, [] {
        puts("[once]  t3 fired");
    });
    (void)t3;

    // Two independent Timer instances should not interfere
    {
        Timer timer2(CallbackMode::Inline);
        timer2.repeat(150ms, [] { puts("[timer2/inline] tick"); });
        std::this_thread::sleep_for(500ms);
    }  // timer2 destroyed here — all tasks cancelled, threads joined

    puts("[done] timer2 destroyed cleanly");
    std::this_thread::sleep_for(300ms);

    return 0;
}
