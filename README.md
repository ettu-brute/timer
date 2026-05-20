# timer

跨平台、header-only 的 C++ 定时器库，精度约 1ms。把 `include/timer.hpp` 丢进项目就能用。

```cpp
#include "timer.hpp"
using namespace ettu;

Timer t;

// 500ms 后触发一次
t.once(500ms, [] { puts("hello"); });

// 每 200ms 触发一次
TimerId id = t.repeat(200ms, [] { puts("tick"); });

// 运行中修改间隔
t.reset(id, 100ms);

// 取消
t.cancel(id);
```

---

## 为什么要重写条件变量

标准库的 `std::condition_variable::wait_for` 在 Windows 上底层依赖系统调度器。Windows 默认的调度时钟频率约为 64 Hz，也就是说调度器每次推进的粒度大约是 **15.6ms**。你请求等 10ms，实际可能睡 16ms 甚至更长，且误差不固定，在负载高的机器上会更糟。

以下是在本机（Windows 10）实测的结果，每种场景跑 20 次取均值：

```
Active code page: 65001
----------------------------------------
测试1 std::condition_variable::wait_for
目标:  10ms | 平均误差:   4841.1 us ( 4.841 ms) | 最大误差:     9192 us ( 9.192 ms) | 最小误差:     2003 us ( 2.003 ms)
目标:  50ms | 平均误差:   8460.0 us ( 8.460 ms) | 最大误差:    12875 us (12.875 ms) | 最小误差:     3059 us ( 3.059 ms)
目标: 100ms | 平均误差:   7462.6 us ( 7.463 ms) | 最大误差:    14669 us (14.669 ms) | 最小误差:      629 us ( 0.629 ms)
目标: 500ms | 平均误差:   7156.6 us ( 7.157 ms) | 最大误差:    15353 us (15.353 ms) | 最小误差:       82 us ( 0.082 ms)
----------------------------------------
----------------------------------------
测试2 timeBeginPeriod 全局精度影响对比
目标:  10ms | 平均误差:    369.9 us ( 0.370 ms) | 最大误差:      972 us ( 0.972 ms) | 最小误差:       57 us ( 0.057 ms)
目标:  50ms | 平均误差:    338.2 us ( 0.338 ms) | 最大误差:      979 us ( 0.979 ms) | 最小误差:        0 us ( 0.000 ms)
目标: 100ms | 平均误差:    277.8 us ( 0.278 ms) | 最大误差:      881 us ( 0.881 ms) | 最小误差:        5 us ( 0.005 ms)
目标: 500ms | 平均误差:    245.8 us ( 0.246 ms) | 最大误差:      969 us ( 0.969 ms) | 最小误差:       16 us ( 0.016 ms)
----------------------------------------
----------------------------------------
测试3 testMediaTime Windows 媒体定时
目标:  10ms | 平均误差:    271.2 us ( 0.271 ms) | 最大误差:     1076 us ( 1.076 ms) | 最小误差:        8 us ( 0.008 ms)
目标:  50ms | 平均误差:    312.6 us ( 0.313 ms) | 最大误差:      775 us ( 0.775 ms) | 最小误差:        3 us ( 0.003 ms)
目标: 100ms | 平均误差:    384.0 us ( 0.384 ms) | 最大误差:      933 us ( 0.933 ms) | 最小误差:       65 us ( 0.065 ms)
目标: 500ms | 平均误差:    213.6 us ( 0.214 ms) | 最大误差:      906 us ( 0.906 ms) | 最小误差:        2 us ( 0.002 ms)
----------------------------------------
```

默认条件变量平均误差 5~10ms，最大能差到 15ms 整。`timeBeginPeriod` 和媒体定时器（`timeSetEvent`）都能把误差压到 1ms 以内。数字接近，问题在于副作用——选哪个。

---

## 为什么用 `timeSetEvent` 而不是 `timeBeginPeriod`

两者精度差不多，但 `timeBeginPeriod(1)` 的行为因系统版本而异，且每个版本都有各自的问题。

**Windows 10 2004 以前（含 Windows 7/8/8.1）：影响整个系统。** `timeBeginPeriod(1)` 会把系统全局的时钟中断频率从 64 Hz 强拉到 1000 Hz，整台机器上所有进程都要承受更高的上下文切换和调度开销。任何一个库（包括驱动和音频栈）调了它，效果就扩散到全系统。如果异常路径漏掉了配对的 `timeEndPeriod`，进程从启动到退出都在以 1000 Hz 跑中断，没有任何提示。

**Windows 10 2004 及之后：影响整个调用进程。** 微软做了优化，精度提升不再扩散到其他进程，但调用进程内部所有的定时器操作全部进入高精度模式。这意味着进程整个生命周期内 CPU 都无法进入深睡眠，功耗代价持续存在——即便 99% 的时间根本不需要高精度。

**Windows 11 上可能被直接拒绝。** 当调用进程的窗口最小化或对用户不可见时，Windows 11 可能拒绝 `timeBeginPeriod(1)` 的请求，悄悄退回默认精度，没有任何错误返回。

`timeSetEvent` 不做这些。它触发的是绑定到特定 `HANDLE` 的一次性硬件定时器事件。精确唤醒发生一次，针对这一次调用，`timeKillEvent` 之后立刻清理，系统其他地方完全不受影响。99% 的时间定时器空闲，调度器维持默认频率，功耗正常；需要高精度的那 1% 时间，单独触发一个硬件事件。

`PrecisionCV::wait_until` 的 Windows 实现就是这个思路：创建事件，针对这个事件挂一个媒体定时器，用 `WaitForMultipleObjects` 等待（同时监听 `notify_one()` 的中断事件），等待结束立刻销毁定时器和事件。作用域完全可控，用完无痕。

---

## 设计

### `PrecisionCV`

`std::condition_variable` 在 Windows 上精度差的根源是 `wait_until` 底层调的是 `SleepConditionVariableCS`，受系统调度量子限制。`PrecisionCV` 在 Windows 上把等待原语整个替换掉。

Linux 和 macOS 上研究还不深入，暂时直接复用 `std::condition_variable` 的默认精度。等具体场景有需要时，先用 `tests/test_diff.cpp` 实测误差，如果不可接受再寻求替换方案。**TODO**

Windows 实现用两个 auto-reset 事件：
- `m_interrupt`：`notify_one()` 触发，用于提前唤醒
- 每次调用单独创建的 `timer_event`：由媒体定时器在 deadline 触发

`WaitForMultipleObjects(2, handles, FALSE, INFINITE)` 等着任意一个发信号。哪个先来就先醒。`cancel()` 和 `reset()` 可以立刻打断正在 sleep 的 ticker，不需要忙等。

### Ticker 线程

一个线程跑 `tick_loop()`，做两件事循环：

1. **空闲等待**：`m_cv.wait(lk, pred)` 直到堆非空。没有任务时 CPU 占用为零。
2. **精度等待**：`m_cv.wait_until(lk, deadline)` 等到最近的任务 deadline。醒来后把所有到期任务排空，重复性任务重新入堆，派发回调。

堆是 `std::priority_queue`（按 deadline 排序的最小堆）。插入 deadline 更早的新任务时会通过 `notify_one()` 打断当前等待，ticker 立刻重新评估。

### 回调线程（`CallbackMode::Async`）

默认情况下，触发的回调先推进 `std::queue`，由独立的回调线程执行。回调的延迟和计时器的精度完全解耦——一个阻塞 50ms 的慢回调不会影响下一次 tick。ticker 线程只做一件事：准时醒来。

`CallbackMode::Inline` 跳过回调线程，直接在 ticker 上执行。只在回调本身极快（比如递增一个 atomic）的场景下用。

### 取消与重置

`std::priority_queue` 不支持按值删除中间元素——要从堆里把一个任务直接抠出来，得自己实现一套带索引的堆，成本不低。所以这里换了个思路：`cancel()` 不去动堆，而是把这个 ID 记到 `m_cancelled` 集合里作为"作废标记"。等 ticker 正常出堆轮到这个任务时，先查一下集合，如果在里面就直接丢掉、不执行回调。代价是被取消的任务还会在堆里占位到它原本的 deadline，换来的是 `cancel()` 本身是 O(log n) 插入一次，逻辑简单不易错。

`reset()` 复用同一套机制：把旧 ID 标记作废，创建一个带新间隔的新任务，然后在 `m_redirect` 里记录旧 ID → 新 ID 的映射。调用方继续拿原来的 `TimerId` 用，`resolve()` 在内部透明地把它翻译成存活的那个 ID。`is_active()`、`remaining()`、`cancel()` 全部经过 `resolve()`，对调用方完全透明。

---

## API

```cpp
namespace ettu {

// CallbackMode::Async  — 回调在独立线程执行（默认）
// CallbackMode::Inline — 回调在 ticker 线程执行，必须够快
explicit Timer(CallbackMode mode = CallbackMode::Async);

// delay 后触发一次
TimerId once(std::chrono::milliseconds delay, std::function<void()> callback);

// 每隔 interval 触发一次
TimerId repeat(std::chrono::milliseconds interval, std::function<void()> callback);

// 取消任务，对已取消或无效 ID 调用是 no-op
void cancel(TimerId id);

// 修改现有任务的间隔并重新开始计时，ID 不变
// 如果 ID 不存在返回 false
bool reset(TimerId id, std::chrono::milliseconds new_interval);

// 任务是否还在等待触发
bool is_active(TimerId id) const;

// 距离下次触发的剩余时间，ID 不存在返回 -1ms
std::chrono::milliseconds remaining(TimerId id) const;

} // namespace ettu
```

---

## 集成

header-only，把 `include/timer.hpp` 复制进项目直接 include。Windows 下依赖 `winmm.lib`——MSVC 不用管，头文件里的 `#pragma comment(lib, "winmm.lib")` 会自动链接；MinGW 或其他工具链需要手动加 `-lwinmm`。

CMake：

```cmake
add_library(timer_headers INTERFACE)
target_include_directories(timer_headers INTERFACE include)
if(WIN32)
    target_link_libraries(timer_headers INTERFACE winmm)
endif()
```

在 MSVC 2019/2022 上测试通过。

---

## 测试

```
tests/test_basic.cpp      — once(100ms) 误差在 5ms 以内
tests/test_cancel.cpp     — 已取消的任务不触发，重复 cancel 不崩溃
tests/test_periodic.cpp   — repeat(50ms) 跑 20 次，累计漂移 < 10ms
tests/test_reset.cpp      — reset() 立刻生效新间隔
tests/test_precision.cpp  — 1000 次触发的 P99 延迟 < 3ms
tests/test_diff.cpp       — 对比 std::cv、timeBeginPeriod、timeSetEvent 的精度基准
```

```sh
cmake -B build
cmake --build build --config Release
ctest --test-dir build -C Release -V
```
