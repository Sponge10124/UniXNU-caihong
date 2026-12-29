// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

// Keep old idle hysteresis for normal downshifts. Sleep and a newly
// binding temperature ceiling must not wait for another 3-16 polls.
static inline bool opdDown036(unsigned &count, unsigned threshold, bool limited) {
    if (limited || ++count >= threshold) {
        count = 0;
        return true;
    }
    return false;
}

// Do not maintain an animation floor on *every* inactive sibling during
// background decoding. The scheduler can still raise its real load vote.
static inline bool opdUnused036(bool gaming, bool touch, unsigned domain,
                                unsigned long long raw, unsigned long long filtered,
                                int hottest, bool poster) {
    return domain && !gaming && !touch && raw < 120u && filtered < 120u &&
           (poster || hottest >= 82000);
}

// At fixed clock the GMU AB vote still changes on entry/exit of the seeded
// bandwidth state. High rows already use 65%, and a real GBIF sample wins.
static inline bool opdSeed036(unsigned state, unsigned row, unsigned measured,
                             bool active, bool awake, bool valid, bool cooling) {
    return state == 2u && row < 8u && !measured && active && awake && valid && !cooling;
}
