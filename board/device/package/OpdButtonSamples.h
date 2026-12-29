// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// Two independent observer transactions. A busy GPIO must not discard
// a power event, nor can a noisy PON input cancel a volume-down release.
struct OpdButtonSamples {
    unsigned previous=0, valid=0, stable=0, sent=0, failures[2]={};
    void sample(unsigned bits, unsigned ok) {
        for (unsigned i=0;i<2;++i) {
            const unsigned mask=i ? 8u : 6u;
            if (!(ok & (1u<<i))) {
                valid &= ~mask;
                // Do not leave the system synthesizing repeats on bus loss.
                if (failures[i]<16 && ++failures[i]==16) stable &= ~mask;
                continue;
            }
            failures[i]=0;
            const unsigned settled=valid & mask & ~(bits ^ previous);
            stable=(stable & ~settled) | (bits & settled);
            previous=(previous & ~mask) | (bits & mask);
            valid |= mask;
        }
    }
    template<class Send> int deliver(Send fn) {
        if (sent==stable) return 0;
        const int rc=fn(stable);
        if (!rc) sent=stable;
        return rc;
    }
};
