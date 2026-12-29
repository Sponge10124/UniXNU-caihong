// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

// A rotation can start without a touch and before a second flip. Wait for
// actual work following a measured orientation edge. Consume it once, even
// when the governor is already fast enough. Never drive idle panel updates
// from a static pose, an initial observation, or a stale wake transition.
struct OpdTurnDemand029 {
    unsigned previous = 0;
    unsigned long long remaining = 0;
    unsigned edges = 0;
    unsigned consumed = 0;

    bool take(unsigned pose, unsigned long long dt, bool allowed, bool submit, bool fence) {
        const bool measured = pose >= 1u && pose <= 4u;
        const bool changed = measured && previous && pose != previous;
        previous = measured ? pose : 0u;
        if (!allowed || !measured || !dt || dt > 32000000ull) {
            remaining = 0;
            return false;
        }
        if (changed) {
            ++edges;
#if OPD_RUNTIME_033
            remaining = 350000000ull;
#else
            remaining = 64000000ull;
#endif
        } else {
            remaining = dt < remaining ? remaining - dt : 0;
        }
        if (!remaining || (!submit && !fence)) return false;
        remaining = 0;
        ++consumed;
        return true;
    }

    static unsigned floor(bool consumedNow, unsigned level, unsigned target, unsigned ceiling
#if OPD_RUNTIME_033
                          , int temperature = 0
#endif
                          ) {
#if OPD_RUNTIME_033
        // Pre-boost rotation start to 770 MHz (level 10) while cool (< 85 C)
        // to avoid initial 11.8 ms rotation lag; preserve stronger decisions and thermal caps.
        const unsigned want = (temperature < 850 && ceiling >= 10u) ? 10u : 6u;
        return consumedNow && level < want && target < want && ceiling >= want ? want : target;
#else
        // The existing cold-submit path uses level 6 for light activity.
        // Preserve any stronger decision and all subsequent thermal caps.
        return consumedNow && level < 6u && target < 6u && ceiling >= 6u ? 6u : target;
#endif
    }
};
