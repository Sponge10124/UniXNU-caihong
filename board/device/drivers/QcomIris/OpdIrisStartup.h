// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// OPD2404 / 22G100. These are driver stages, not elapsed time or a
// requirement to be connected to a wireless network or a USB host.
struct OpdIrisStartup {
    enum { Usb = 1, Audio = 2, Rpc = 4, Wifi = 8, PollMs = 250, Attempts = 120 };
    static unsigned missing(int usb, unsigned started, int audio, int rpc, unsigned wifi) {
        return (usb == 12 && started == 1 ? 0u : unsigned(Usb)) |
               (audio >= 20 ? 0u : unsigned(Audio)) |
               (rpc >= 2 ? 0u : unsigned(Rpc)) |
               (wifi == 18 ? 0u : unsigned(Wifi));
    }
    unsigned consecutive = 0;
    bool ready(unsigned mask) {
        consecutive = mask ? 0 : consecutive + 1;
        return consecutive >= 2;
    }
};

// All three fixed registers are in one 2 MiB range. With a 32-bit input
// and 4 KiB granule, they need two child tables beyond the prepared root.
// During bank and stream selection the allocator can only consume this pool.
struct OpdIrisBootTables {
    struct Page { uint64_t pa; volatile uint64_t *va; };
    Page pending[2] = {};
    unsigned count = 0;
    bool restricted = false;

    template<typename Create>
    bool warm(Create create) {
        if (restricted || count) return false;
        while (count < 2) {
            if (create(&pending[count].pa, &pending[count].va)) return false;
            ++count;
        }
        restricted = true;
        return true;
    }
    bool take(uint64_t *pa, volatile uint64_t **va) {
        if (!count) return false;
        const Page &page = pending[--count];
        *pa = page.pa;
        *va = page.va;
        return true;
    }
};
