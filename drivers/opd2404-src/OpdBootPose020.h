// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

// The orientation service may subscribe after the only face-up edge. It
// cannot infer the in-plane axis from gravity when the device is flat.
// Only borrow an already latched portrait layout once during cold startup.
// No inference when the panel is direct (two landscape directions), during
// rotation, after a sleep or once a real upright sample has been delivered.
struct OpdBootPose020 {
    uint64_t began=0, stamp=0;
    uint32_t firstLatch=0;
    bool ended=false;

    bool usePanel(unsigned measured, bool seenUpright, uint64_t t, uint64_t first,
                  uint64_t second, bool portrait, uint32_t latches) {
        if (ended || !second || !first || t<first) return false;
        const uint64_t age=(t-first)/second;
        if (seenUpright || measured==6 || age>=120) { ended=true; return false; }
        if (measured!=5 || !portrait || latches<8 || age<2) {
            began=0;
            if (stamp) ended=true;
            return false;
        }
        if (stamp) {
            if (t>=stamp && t-stamp<second) return true;
            ended=true;
            return false;
        }
        if (!began) { began=t; firstLatch=latches; return false; }
        if (t<began || t-began<second/4 || latches<=firstLatch) return false;
        // Delivery is acknowledged only after the caller submits report 5.
        return true;
    }
};
