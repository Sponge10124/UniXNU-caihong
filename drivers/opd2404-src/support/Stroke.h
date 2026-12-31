#pragma once
#include "GpuSamples.h"
// Only the DVFS worker accesses this fixed ring. No addresses, coordinates or task names.
struct CaiGestures {
    struct Window { unsigned id; uint64_t ns, frames, stall, longest, allBusy;
        CaiGpuStats gpu{}; uint64_t clockNs=0, warmNs=0, weighted[4]={};
        void sample(uint64_t elapsed,const unsigned (&levels)[4],bool warm) {
            for (unsigned v : levels) if (!v || v>255) return;
            if (!elapsed || elapsed>250000000 || clockNs>86400000000000ULL) return;
            for (unsigned i=0;i<4;++i) weighted[i]+=levels[i]*elapsed;
            clockNs+=elapsed;
            if(warm)warmNs+=elapsed;
        }
        unsigned mhz(unsigned i) const {
            return clockNs && i<4 ? unsigned((weighted[i]*192+clockNs*5)/(clockNs*10)) : 0;
        }
    };
    Window ring[8]{};
    unsigned seq=0;
    uint64_t idle=0;
    void add(bool valid,bool touch,uint64_t ns,uint64_t frames,bool saturated) {
        if (!valid) { idle=500000000;return; }
        if (!touch) { if (idle<500000000) idle+=ns; return; }
        if (!seq || idle>=500000000) {
            ++seq;
            ring[seq%8]={seq,0,0,0,0,0};
        }
        idle=0;
        Window &w=ring[seq%8];
        w.ns+=ns; w.frames+=frames;
        if(saturated)w.allBusy+=ns;
        w.stall=frames?0:w.stall+ns;
        if(w.longest<w.stall)w.longest=w.stall;
    }
};
