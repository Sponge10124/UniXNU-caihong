#pragma once
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

// Mercury encodes independent full-panel MRT frames. A 16 ms semaphore
// timeout used to queue a frame without accounting for its later completion.
// Permit one overlap after a panel tick. Count *all* debt, even on timeout.
// No GPU work, submit lock, or callback runs inside this critical section.
struct OpdPosterPacer {
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;
    static constexpr auto tick = std::chrono::nanoseconds((1000000000LL + 119) / 120);
    static constexpr auto limit = std::chrono::milliseconds(16);
    struct Admission { unsigned depth, peak; bool timeout; };
    struct State {
        unsigned pending = 0, peak = 0;
        Time last{};
        Time next(Time now, Time end) const {
            if (!pending || now >= end) return now;
            if (pending >= 2 || last + tick >= end) return end;
            return last + tick > now ? last + tick : now;
        }
        Admission push(Time now, Time end) {
            const bool timeout = pending >= 2 && now >= end;
            last = now;
            if (++pending > peak) peak = pending;
            return {pending, peak, timeout};
        }
        void pop() { if (pending) --pending; }
    };
    Admission enter() {
        const Time end = Clock::now() + limit;
        std::unique_lock<std::mutex> lock(mu);
        for (;;) {
            const Time now = Clock::now();
            const Time until = state.next(now, end);
            if (until <= now) return state.push(now, end);
            ready.wait_until(lock, until);
        }
    }
    void retire() {
        { std::lock_guard<std::mutex> lock(mu); state.pop(); }
        ready.notify_all();
    }
private:
    std::mutex mu;
    std::condition_variable ready;
    State state;
};
static inline OpdPosterPacer &opdPosterPacer() {
    static OpdPosterPacer pacer;
    return pacer;
}
