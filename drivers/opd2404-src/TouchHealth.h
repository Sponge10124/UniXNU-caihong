// SPDX-License-Identifier: BSD-2-Clause-Patent
// OPD2404 NT36532E point mode. Adapted from PadTouchGpio.inc at d573282f.
// No full-frame firmware or flash writes. One instance per SPI worker.
#pragma once
#include <stdint.h>
struct CaiTouchHealth {
    enum Kind : unsigned { Data, Empty, Beat, Watchdog };
    unsigned wdt=0, failures=0, checks=0, invalid=0;
    uint64_t next=0;
    bool checksum=false;
    Kind classify(const uint8_t (&p)[65],bool &badSum) {
        bool beat=true, fault=true, empty=true;
        uint8_t sum=0;
        for (unsigned i=0;i<65;++i) {
            if (i<6) { beat &= p[i]==0x77; fault &= p[i]==0xfd || p[i]==0xfe; }
            empty &= p[i]==0xff;
            sum=static_cast<uint8_t>(sum+p[i]);
        }
        wdt=fault ? wdt+(wdt<4) : 0;
        badSum=!beat && !fault && !empty && sum!=0;
        return beat ? Beat : fault ? Watchdog : empty ? Empty : Data;
    }
    bool shouldReload(uint64_t now,bool sleeping) const {
        return wdt==4 && !sleeping && failures<3 && now>=next;
    }
    unsigned beginReload() {
        wdt=0;
        if (failures<3) ++failures;
        return 500u<<failures;
    }
    void onReloadSuccess() {
        wdt=0;
        failures=0;
        next=0;
        invalid=0;
    }
    bool releaseAfterErrors() {
        if (invalid<4) ++invalid;
        return invalid==4;
    }
    void accepted(unsigned count, bool badSum) {
        invalid=0;
        // This unit's image differs from the upstream image. Require evidence
        // from real, in-range contacts before enforcing its point checksum.
        if (!count) return;
        if (!checksum) {
            checks=badSum ? 0 : checks+1;
            checksum=checks>=8;
        }
        if (!badSum) { failures=0; next=0; }
    }
};
