// SPDX-License-Identifier: BSD-2-Clause-Patent
// Optional isolation test for OPD2404 point mode. Input samples are left intact.
#pragma once
#include "NvtTouchCore.h"

struct TouchSelection {
    enum { Single, Groups, MultiStart, MultiGroups, MultiFrames, Peak, Near, Lost };
    int owner = 0;
    bool hadMulti = false;

    void reset() { owner = 0; hadMulti = false; }

    // A group runs from the first contact until all contacts have lifted.
    // In single mode a second contact can never inherit an ongoing drag.
    unsigned select(const nvt_contact *&points, unsigned n, volatile uint32_t *stats) {
        if (!n) { reset(); return 0; }
        unsigned ids = 0;
        for (unsigned i = 0; i < n; ++i) {
            const unsigned id = points[i].tracking_id;
            if (id > 0 && id <= 10) ids |= 1u << id;
        }
        const unsigned live = __builtin_popcount(ids);
        if (!owner) {
            owner = points[0].tracking_id;
            stats[Groups] = stats[Groups] + 1;
            if (live > 1) stats[MultiStart] = stats[MultiStart] + 1;
        }
        if (live > stats[Peak]) stats[Peak] = live;
        if (live > 1) {
            if (!hadMulti) stats[MultiGroups] = stats[MultiGroups] + 1;
            hadMulti = true;
            stats[MultiFrames] = stats[MultiFrames] + 1;
            // A compact indicator of very close pairs. No positions are logged.
            for (unsigned i = 1; i < n; ++i) {
                const int dx = points[i].x - points[0].x, dy = points[i].y - points[0].y;
                if (points[i].tracking_id != points[0].tracking_id &&
                    dx >= -160 && dx <= 160 && dy >= -160 && dy <= 160) {
                    stats[Near] = stats[Near] + 1;
                    break;
                }
            }
        }
        if (!stats[Single]) return n;
        if (owner < 0) return 0;
        for (unsigned i = 0; i < n; ++i) {
            if (points[i].tracking_id == owner) {
                points += i;
                return 1;
            }
        }
        owner = -1;
        stats[Lost] = stats[Lost] + 1;
        return 0;
    }
};
