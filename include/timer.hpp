#pragma once

// ─────────────────────────────────────────────────────────────────────────────
//  timer.hpp —  cross-platform header-only timer
//
//  Author : ettu-brute
//  Date   : 2026-05-18
// ─────────────────────────────────────────────────────────────────────────────

#include <chrono>
#include <functional>
#include <queue>
#include <thread>
#include <mutex>
#include <atomic>
#include <unordered_set>
#include <unordered_map>
#include <cstdint>

#ifdef _WIN32
#    ifndef WIN32_LEAN_AND_MEAN
#        define WIN32_LEAN_AND_MEAN
#    endif
#    include <windows.h>
#    include <mmsystem.h>
#    pragma comment(lib, "winmm.lib")
#else
#    include <condition_variable>
#endif

namespace ettu {

// ─── Public types ─────────────────────────────────────────────────────────────

using TimerId = uint64_t;   // 0 = invalid

enum class CallbackMode
{
    Async,   // separate callback thread (default): slow callbacks don't affect precision
    Inline,  // ticker thread runs callbacks directly: must be fast
};

// ─── Internal detail ──────────────────────────────────────────────────────────

namespace detail {

using Clock     = std::chrono::steady_clock;
using TimePoint = Clock::time_point;
using ms        = std::chrono::milliseconds;

// ── PrecisionCV ───────────────────────────────────────────────────────────────
// A condition-variable-like primitive that guarantees ~1ms wake precision.
//
// Windows : timeSetEvent (multimedia timer) fires the wakeup event; a second
//           auto-reset event (m_interrupt) handles notify_one() interrupts.
//           Both handles are waited on with WaitForMultipleObjects so either
//           can unblock the waiter.  The multimedia timer raises the OS timer
//           resolution only while active; timeKillEvent releases it immediately.
//
// Linux / macOS : thin wrapper around std::condition_variable, whose
//           underlying clock_nanosleep / mach_wait_until already gives
//           sub-millisecond precision.

#ifdef _WIN32

// Callback invoked by the multimedia timer — must be __stdcall (CALLBACK).
static void CALLBACK precision_timer_cb(UINT, UINT, DWORD_PTR user, DWORD_PTR, DWORD_PTR)
{
    SetEvent(reinterpret_cast<HANDLE>(user));
}

#endif  // _WIN32

class PrecisionCV
{
public:

#ifdef _WIN32

    PrecisionCV()
    {
        m_interrupt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    }

    ~PrecisionCV()
    {
        CloseHandle(m_interrupt);
    }

    void notify_one()
    {
        SetEvent(m_interrupt);
    }

    template<typename Pred>
    void wait(std::unique_lock<std::mutex>& lk, Pred pred)
    {
        while (!pred())
        {
            lk.unlock();
            WaitForSingleObject(m_interrupt, INFINITE);
            lk.lock();
        }
    }

    void wait_until(std::unique_lock<std::mutex>& lk, TimePoint deadline)
    {
        auto now = Clock::now();
        if (deadline <= now)
        { 
            return;
        }

        auto raw_ms   = std::chrono::duration_cast<ms>(deadline - now).count();
        DWORD delay   = static_cast<DWORD>(raw_ms > 0 ? raw_ms : 1);

        HANDLE timer_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);

        MMRESULT tid = timeSetEvent(
            delay, 1,
            precision_timer_cb,
            reinterpret_cast<DWORD_PTR>(timer_event),
            TIME_ONESHOT | TIME_CALLBACK_FUNCTION
        );

        lk.unlock();
        HANDLE handles[2] = { timer_event, m_interrupt };
        WaitForMultipleObjects(2, handles, FALSE, INFINITE);
        lk.lock();

        if (tid != 0) 
        { 
            timeKillEvent(tid); 
        }
        CloseHandle(timer_event);
    }

private:
    HANDLE m_interrupt;

#else   // Linux / macOS

    void notify_one()
    {
        m_cv.notify_one();
    }

    template<typename Pred>
    void wait(std::unique_lock<std::mutex>& lk, Pred pred)
    {
        m_cv.wait(lk, pred);
    }

    void wait_until(std::unique_lock<std::mutex>& lk, TimePoint deadline)
    {
        m_cv.wait_until(lk, deadline);
    }

private:
    std::condition_variable m_cv;

#endif

public:
    PrecisionCV(const PrecisionCV&)            = delete;
    PrecisionCV& operator=(const PrecisionCV&) = delete;
};

// ── Task node ─────────────────────────────────────────────────────────────────

struct Task
{
    TimerId                id;
    TimePoint              deadline;
    ms                     interval;   // zero = once, >0 = repeat
    std::function<void()>  callback;

    bool operator>(const Task& o) const { return deadline > o.deadline; }
};

}  // namespace detail

// ─── Timer ────────────────────────────────────────────────────────────────────

class Timer
{
public:

    explicit Timer(CallbackMode mode = CallbackMode::Async)
        : m_mode(mode)
    {
        m_ticker = std::thread([this] { tick_loop(); });
        if (m_mode == CallbackMode::Async)
        {
            m_cb_thread = std::thread([this] { callback_loop(); });
        }
    }

    ~Timer()
    {
        {
            std::lock_guard<std::mutex> lk(m_mu);
            m_stop = true;
        }
        m_cv.notify_one();

        if (m_ticker.joinable())
        {
            m_ticker.join();
        }

        if (m_mode == CallbackMode::Async)
        {
            {
                std::lock_guard<std::mutex> lk(m_cb_mu);
                m_cb_stop = true;
            }
       
            m_cb_cv.notify_one();
            if (m_cb_thread.joinable())
            {
                m_cb_thread.join(); 
            }
        }
    }

    // ── Add tasks ──────────────────────────────────────────────────────────────

    TimerId once(std::chrono::milliseconds delay, std::function<void()> callback)
    {
        return add_task(delay, detail::ms::zero(), std::move(callback));
    }

    TimerId repeat(std::chrono::milliseconds interval, std::function<void()> callback)
    {
        return add_task(interval, interval, std::move(callback));
    }

    // ── Modify / cancel ────────────────────────────────────────────────────────

    void cancel(TimerId id)
    {
        if (id == 0)
        { 
            return;
        }

        std::lock_guard<std::mutex> lk(m_mu);
        TimerId real = resolve(id);
        m_cancelled.insert(real);
        m_active.erase(real);
        for (auto it = m_redirect.begin(); it != m_redirect.end(); )
        {
            if (it->second == real) 
            {
                it = m_redirect.erase(it); 
            }
            else 
            {
                ++it;
            }
        }
    }

    // reset: change interval and restart countdown (works for both once and repeat)
    bool reset(TimerId id, std::chrono::milliseconds new_interval)
    {
        if (id == 0)
        {
            return false;
        }
        std::function<void()> cb;
        bool was_repeat;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            TimerId real = resolve(id);
            auto it = m_active.find(real);
            if (it == m_active.end())
            {
                return false; 
            }
            cb         = it->second.callback;
            was_repeat = it->second.interval > detail::ms::zero();
            m_cancelled.insert(real);
            m_active.erase(real);
        }
        detail::ms interval = was_repeat ? new_interval : detail::ms::zero();
        TimerId new_id = add_task(new_interval, interval, std::move(cb));

        std::lock_guard<std::mutex> lk(m_mu);
        m_redirect[id] = new_id;
        return true;
    }

    // ── Query ──────────────────────────────────────────────────────────────────

    bool is_active(TimerId id) const
    {
        if (id == 0) 
        { 
            return false;
        }
        std::lock_guard<std::mutex> lk(m_mu);
        return m_active.count(resolve(id)) > 0;
    }

    std::chrono::milliseconds remaining(TimerId id) const
    {
        if (id == 0)
        { 
            return std::chrono::milliseconds(-1);
        }
        std::lock_guard<std::mutex> lk(m_mu);
        auto it = m_active.find(resolve(id));
        if (it == m_active.end())
        { 
            return std::chrono::milliseconds(-1); 
        }
        auto now = detail::Clock::now();
        auto rem = it->second.deadline - now;
        if (rem < std::chrono::nanoseconds::zero())
        { 
            return detail::ms::zero();
        }
        return std::chrono::duration_cast<detail::ms>(rem);
    }

    Timer(const Timer&)            = delete;
    Timer& operator=(const Timer&) = delete;

private:

    // ── Helpers ────────────────────────────────────────────────────────────────

    //  input user id, return real id
    TimerId resolve(TimerId id) const
    {
        auto it = m_redirect.find(id);
        return (it != m_redirect.end()) ? it->second : id;
    }

    TimerId add_task(detail::ms delay, detail::ms interval, std::function<void()> cb)
    {
        TimerId id = m_next_id.fetch_add(1, std::memory_order_relaxed);
        detail::Task task{ id, detail::Clock::now() + delay, interval, std::move(cb) };
        bool notify_early;
        {
            std::lock_guard<std::mutex> lk(m_mu);
            notify_early = m_heap.empty() || task.deadline < m_heap.top().deadline;
            m_active[id] = task;
            m_heap.push(std::move(task));
        }

        if (notify_early)
        { 
            m_cv.notify_one(); 
        }
        return id;
    }

    void dispatch(std::function<void()> cb)
    {
        if (m_mode == CallbackMode::Async)
        {
            std::lock_guard<std::mutex> lk(m_cb_mu);
            m_cb_queue.push(std::move(cb));
            m_cb_cv.notify_one();
        }
        else
        {
            try { cb(); } catch (...) {}
        }
    }

    // ── Ticker thread ──────────────────────────────────────────────────────────

    void tick_loop()
    {
        std::unique_lock<std::mutex> lk(m_mu);
        while (true)
        {
            // Phase 1: idle wait until heap is non-empty
            m_cv.wait(lk, [this] { return m_stop || !m_heap.empty(); });
            if (m_stop)
            {
                break;
            }

            // Phase 2: precision wait until nearest deadline (interruptible)
            auto deadline = m_heap.top().deadline;
            m_cv.wait_until(lk, deadline);
            if (m_stop) 
            {
                break; 
            }

            // Phase 3: drain all due tasks
            auto now = detail::Clock::now();
            while (!m_heap.empty() && m_heap.top().deadline <= now)
            {
                detail::Task task = m_heap.top();
                m_heap.pop();

                if (m_cancelled.count(task.id))
                {
                    m_cancelled.erase(task.id);
                    continue;
                }

                if (task.interval > detail::ms::zero())
                {
                    task.deadline += task.interval;
                    m_active[task.id].deadline = task.deadline;
                    auto cb = task.callback;
                    m_heap.push(std::move(task));
                    dispatch(std::move(cb));
                }
                else
                {
                    m_active.erase(task.id);
                    dispatch(std::move(task.callback));
                }
            }
        }
    }

    // ── Callback thread (Async mode) ───────────────────────────────────────────

    void callback_loop()
    {
        std::unique_lock<std::mutex> lk(m_cb_mu);
        while (true)
        {
            m_cb_cv.wait(lk, [this] { return m_cb_stop || !m_cb_queue.empty(); });
            while (!m_cb_queue.empty())
            {
                auto cb = std::move(m_cb_queue.front());
                m_cb_queue.pop();
                lk.unlock();
                try { cb(); } catch (...) {}
                lk.lock();
            }
            if (m_cb_stop)
            { 
                break;
            }
        }
    }

    // ── State ──────────────────────────────────────────────────────────────────

    CallbackMode           m_mode;
    std::atomic<TimerId>   m_next_id{1};

    mutable std::mutex     m_mu;
    detail::PrecisionCV    m_cv;
    bool                   m_stop{false};

    std::priority_queue<detail::Task,
                        std::vector<detail::Task>,
                        std::greater<detail::Task>> m_heap;

    std::unordered_set<TimerId>               m_cancelled;
    std::unordered_map<TimerId, detail::Task> m_active;
    // user_id, real_id
    std::unordered_map<TimerId, TimerId>      m_redirect;

    std::thread            m_ticker;

    mutable std::mutex     m_cb_mu;
    detail::PrecisionCV    m_cb_cv;
    bool                   m_cb_stop{false};
    std::queue<std::function<void()>> m_cb_queue;
    std::thread            m_cb_thread;
};

}  // namespace ettu
