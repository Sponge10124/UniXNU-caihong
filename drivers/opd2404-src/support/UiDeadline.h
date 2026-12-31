#pragma once
// PadCpuFreq::uiDeadlineBoost, bounded to a recent gesture. No thermal override.
// Refresh the hold only during the original touch window, never from its own tail.
struct UiDeadline {
    uint64_t hold=0, silence=0, extraNs=0, extraCopies=0;
    unsigned starts=0, lifts=0;
    bool update(bool enabled,bool valid,bool warm,bool touching,uint64_t ns,
                uint64_t frames,unsigned peak) {
        if (!enabled || !valid || warm || !ns || ns>40000000) {
            hold=silence=0;
            return false;
        }
        hold=hold>ns?hold-ns:0;
        silence=frames?0:silence+ns;
        if (silence>=40000000) hold=0;
        if (touching && frames && peak>=45) {
            if (!hold) ++starts;
            hold=200000000;
        }
        if (!hold) return false;
        if (!touching) { extraNs+=ns; extraCopies+=frames; }
        return true;
    }
    unsigned row(const Policy &p,unsigned next,unsigned peak,bool active) {
        if (!active || !p.first) return next;
        // Preserve the original board's non-turbo cap and legal LUT entries.
        const unsigned floor=(p.lut[p.top]*(peak>=42?85u:58u)+99)/100;
        unsigned r=next;
        while(r<p.top && p.lut[r]<floor && p.lut[r+1]<=p.cap) ++r;
        if (r>next) ++lifts;
        return r;
    }
};
