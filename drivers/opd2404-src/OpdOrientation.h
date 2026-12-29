#pragma once
#include <stdint.h>

// For report 5 only. Raw accelerometer, gyro and digitizer axes do not
// depend on the UI orientation. Magnitudes are in milli-g.
struct OpdOrientation {
    uint64_t first = 0, previous = 0, since = 0;
    unsigned last = 0, candidate = 0, samples = 0;
    bool seenUpright = false, bootstrap = false;
    bool asleep = false, resumePending = false;
    uint32_t generation = 0;

    static unsigned classify(uint64_t v) {
        const int x=int16_t(v), y=int16_t(v >> 16), z=int16_t(v >> 32);
        const int ax=x<0?-x:x, ay=y<0?-y:y, az=z<0?-z:z;
        const int64_t norm=int64_t(x)*x+int64_t(y)*y+int64_t(z)*z;
        if (norm < 750*750 || norm > 1250*1250) return 0;
        // Use the dominant in-plane axis on a tilted stand. Requiring
        // that it also beat Z by 300 mg ignored many stable inclines.
        if (ax>=550 && ax>=ay+180 && az<900) return x<0?3:4;
        if (ay>=550 && ay>=ax+180 && az<900) return y<0?1:2;
        if (az>=850 && ax<=400 && ay<=400) return z<0?5:6;
        return 0;
    }
    unsigned next(uint64_t sample,uint64_t now,uint64_t second, bool sleeping=false,
                  uint32_t wakeGeneration=0, bool seedFlat=true) {
        if (!second || (previous && now<=previous)) return 0;
        const bool wake = (asleep && !sleeping) || (previous && wakeGeneration!=generation);
        if (wake || (previous && now-previous > second/4))
            resumePending=true;
        asleep=sleeping;
        generation=wakeGeneration;
        if (!first) first=now;
        const unsigned code=classify(sample);
        if (wake || code!=candidate || now-previous>second/8) {
            candidate=code;
            since=now;
            samples=0;
        }
        previous=now;
        if (!code) return 0;
        if (samples<32) ++samples;
        if (samples<4 || now-since<second/16) return 0;
        if (code<=4) seenUpright=true;
        // Only seed a face-up, stationary boot. Never force portrait
        // after an actual upright reading or when the tablet is face down.
        bootstrap=seedFlat && code==5 && !seenUpright && (now-first)/second < 90;
        if (bootstrap && now-since < second/2) return 0;
        last=bootstrap?1:code;
        return last;
    }
    // A held bit does not generate a new 0->1 event. Re-arm once on wake
    // or after a gap, only after a fresh stable upright sample is available.
    bool resumeEdge() const { return !asleep && resumePending && last>=1 && last<=4; }
    void sent() { if (!asleep && last>=1 && last<=4) resumePending=false; }
};
