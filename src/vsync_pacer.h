#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace electron_mpv {

// High-precision cross-platform VSync pacer for libmpv display-sync modes
// (video-sync=display-resample + interpolation). When MPV sets
// MPV_RENDER_FRAME_INFO_BLOCK_VSYNC, the render thread must pace
// mpv_render_context_report_swap() to the display refresh interval; otherwise
// offscreen FBO rendering spins unboundedly and breaks A/V sync.
class VsyncPacer {
public:
    using Clock = std::chrono::steady_clock;

    VsyncPacer() {
#ifdef _WIN32
        // CREATE_WAITABLE_TIMER_MANUAL_RESET (0x1) | CREATE_WAITABLE_TIMER_HIGH_RESOLUTION (0x2)
        // Supported on Windows 10 1803+; falls back to standard waitable timer on older builds.
        constexpr DWORD kHighResFlags = 0x00000001U | 0x00000002U;
        timer_ = CreateWaitableTimerExW(nullptr, nullptr, kHighResFlags, TIMER_ALL_ACCESS);
        if (!timer_) {
            timer_ = CreateWaitableTimerW(nullptr, TRUE, nullptr);
        }
        stop_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
#endif
    }

    ~VsyncPacer() {
#ifdef _WIN32
        if (timer_) {
            CloseHandle(timer_);
            timer_ = nullptr;
        }
        if (stop_event_) {
            CloseHandle(stop_event_);
            stop_event_ = nullptr;
        }
#endif
    }

    VsyncPacer(const VsyncPacer&) = delete;
    VsyncPacer& operator=(const VsyncPacer&) = delete;

    // Resets the phase grid (e.g. when leaving display-sync mode or pausing).
    void reset() {
        active_ = false;
        tick_count_ = 0;
        last_fps_ = 0.0;
    }

    // Signals any in-progress wait to abort immediately (safe to call from any thread).
    void cancel() {
        cancelled_.store(true, std::memory_order_release);
#ifdef _WIN32
        if (stop_event_) {
            SetEvent(stop_event_);
        }
#endif
    }

    // Waits until the next periodic tick at `fps` Hz.
    // Returns true if the tick was reached normally, or false if aborted by shutdown.
    bool waitForNextTick(
        double fps,
        std::mutex& stop_mutex,
        std::condition_variable& stop_cv,
        const bool& stop_flag
    ) {
        if (cancelled_.load(std::memory_order_acquire)) return false;

        if (!(fps > 0.0) || !std::isfinite(fps)) {
            fps = 60.0;
        }
        fps = std::clamp(fps, 10.0, 1000.0);

        const double period_ns_f = 1e9 / fps;
        const auto period_ns = std::chrono::nanoseconds(static_cast<int64_t>(std::llround(period_ns_f)));
        const auto now = Clock::now();

        Clock::time_point target;
        if (!active_ || std::abs(fps - last_fps_) > 0.01) {
            active_ = true;
            last_fps_ = fps;
            origin_ = now;
            tick_count_ = 1;
            target = origin_ + period_ns;
        } else {
            ++tick_count_;
            const auto offset_ns = std::chrono::nanoseconds(
                static_cast<int64_t>(std::llround(static_cast<double>(tick_count_) * period_ns_f))
            );
            target = origin_ + offset_ns;

            if (target <= now) {
                // If we fell behind by more than a full refresh interval (stall, seek, pause),
                // resync the phase origin so we never burst-render catch-up frames.
                if (now - target > period_ns) {
                    origin_ = now;
                    tick_count_ = 0;
                }
                return !cancelled_.load(std::memory_order_acquire);
            }

            // Rebase periodically so tick_count_ * period_ns_f stays well within exact double precision.
            if (tick_count_ >= 1000000) {
                origin_ = target;
                tick_count_ = 0;
            }
        }

        const auto remaining = target - now;

#ifdef _WIN32
        constexpr auto kSpinMargin = std::chrono::microseconds(600);
        if (remaining > kSpinMargin && timer_ && stop_event_) {
            const auto sleep_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(remaining - kSpinMargin).count();
            LARGE_INTEGER due = {};
            due.QuadPart = -(sleep_ns / 100);  // Relative time in 100ns units
            if (due.QuadPart < 0 && SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) {
                HANDLE handles[2] = { stop_event_, timer_ };
                DWORD wait_res = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
                if (wait_res == WAIT_OBJECT_0 || cancelled_.load(std::memory_order_acquire)) {
                    CancelWaitableTimer(timer_);
                    return false;
                }
            }
        } else if (remaining > kSpinMargin) {
            std::unique_lock<std::mutex> lock(stop_mutex);
            if (stop_cv.wait_until(lock, target - kSpinMargin, [&]() {
                    return stop_flag || cancelled_.load(std::memory_order_acquire);
                })) {
                return false;
            }
        }
#else
#ifdef __APPLE__
        // macOS pthread_cond_timedwait timer coalescing can overshoot by ~0.5-1.2ms.
        constexpr auto kSpinMargin = std::chrono::microseconds(1500);
#else
        // Linux futex/hrtimers typically wake within ~50-250us.
        constexpr auto kSpinMargin = std::chrono::microseconds(500);
#endif
        if (remaining > kSpinMargin) {
            std::unique_lock<std::mutex> lock(stop_mutex);
            if (stop_cv.wait_until(lock, target - kSpinMargin, [&]() {
                    return stop_flag || cancelled_.load(std::memory_order_acquire);
                })) {
                return false;
            }
        }
#endif

        while (Clock::now() < target) {
            if (cancelled_.load(std::memory_order_acquire)) return false;
            cpuRelax();
        }
        return !cancelled_.load(std::memory_order_acquire);
    }

private:
    static inline void cpuRelax() {
#ifdef _WIN32
        YieldProcessor();
#elif defined(__x86_64__) || defined(__i386__)
        __builtin_ia32_pause();
#elif defined(__aarch64__) || defined(__arm__)
        asm volatile("yield" ::: "memory");
#else
        std::this_thread::yield();
#endif
    }

    bool active_ = false;
    double last_fps_ = 0.0;
    Clock::time_point origin_{};
    int64_t tick_count_ = 0;
    std::atomic<bool> cancelled_{false};

#ifdef _WIN32
    HANDLE timer_ = nullptr;
    HANDLE stop_event_ = nullptr;
#endif
};

}  // namespace electron_mpv
