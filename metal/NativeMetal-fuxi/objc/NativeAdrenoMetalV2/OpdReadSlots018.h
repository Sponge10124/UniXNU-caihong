#pragma once
#include <atomic>

// Only independent, read-only shadow reservations in backboardd qualify.
// Two outstanding fences bound the number of workers even if callbacks stall.
// Slots live until the serial completion lane has observed the worker result.
struct OpdReadSlots018 {
    std::atomic<unsigned> pending{0}, overlaps{0}, full{0};
    bool acquire() {
        unsigned n = pending.load(std::memory_order_relaxed);
        while (n < 2) {
            if (pending.compare_exchange_weak(n, n + 1, std::memory_order_acq_rel,
                                             std::memory_order_relaxed)) {
                if (n) overlaps.fetch_add(1, std::memory_order_relaxed);
                return true;
            }
        }
        full.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    void release() {
        pending.fetch_sub(1, std::memory_order_release);
    }
};
