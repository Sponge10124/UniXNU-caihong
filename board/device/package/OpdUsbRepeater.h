// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

// OPD2404 / PM8550B. Call only after the initial enable and tuning writes.
// The PHY may need longer than 50 us to report OK. Retry status reads only,
// never repeat a power sequence or accept stale data after an SPMI error.
struct OpdRepeaterStatus {
    unsigned reads = 0, errors = 0;
    uint8_t value = 0;

    template<class Read, class Delay>
    bool ready(uint8_t mask, Read read, Delay delay) {
        for (unsigned i = 0; i < 12; ++i) {
            delay(i);
            ++reads;
            value = 0;
            if (!read(&value)) {
                value = 0;
                if (++errors == 3) break;
                continue;
            }
            if (value & mask) return true;
        }
        return false;
    }
};
