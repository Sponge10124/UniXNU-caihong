// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

// Single writer, the CPU governor. All inputs are already available there.
// A quiet interval authorizes a one-poll confirmation only on the downward
// edge. The existing policy still decides the target and all upper limits.
struct OpdDdr037 {
    unsigned previous = 0, run = 0;
    unsigned eligible = 0, deferred = 0, rebound = 0;
    bool pending = false;

    void clear(unsigned target) {
        if (pending && target > previous) ++rebound;
        pending = false;
        run = 0;
    }

    // Called only for a strictly lower vote after the original thermal and
    // sleep caps. A deferred vote is resolved at the very next observation.
    bool lower(bool due, unsigned current, unsigned target, bool quiet) {
        if (pending) {
            clear(target);
            return true;
        }
        quiet = quiet && current <= 5u && target >= 2u;
        if (quiet && due) ++eligible;
        // Example: 5 held for 7 polls requesting 4, then 3 on poll 8.
        // Avoid writing 3 then immediately restoring 4 on a single dip.
        if (quiet && due && run >= 2u && previous == target + 1u) {
            pending = true;
            ++deferred;
        }
        run = (!quiet || due) ? 0u : (previous != target ? 1u : run < 2u ? run + 1u : 2u);
        previous = target;
        return due && !pending;
    }
};
