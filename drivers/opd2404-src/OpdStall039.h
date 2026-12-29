// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Only the existing 15 s board reporter calls observe(). No timers or wakeups
// here. A zero delta merely means no activity was seen on that core.
namespace OpdStall039 {
constexpr unsigned cores = 8;
struct Sample {
    uint32_t polls, phase;
    uint32_t timer[cores], ipi[cores], idle[cores];
};

struct Monitor {
    Sample last;
    unsigned unchanged;

    // A nonzero return is the number of consecutive unchanged intervals.
    // Emit at most five snapshots per episode, even during a permanent stall.
    unsigned observe(const Sample &now, Sample &delta) {
        if (!last.phase || !now.phase || now.polls != last.polls) {
            unchanged = 0;
        } else if (unchanged <= 16) {
            ++unchanged;
        }
        const bool emit = unchanged && !(unchanged & (unchanged - 1));
        if (emit) {
            delta.polls = now.polls;
            delta.phase = now.phase;
            for (unsigned i = 0; i < cores; ++i) {
                delta.timer[i] = now.timer[i] - last.timer[i];
                delta.ipi[i] = now.ipi[i] - last.ipi[i];
                delta.idle[i] = now.idle[i] - last.idle[i];
            }
        }
        // Deltas always cover the latest reporting period, even after
        // skipped intervals. Unsigned subtraction handles counter rollover.
        last = now;
        return emit ? unchanged : 0;
    }
};
}
