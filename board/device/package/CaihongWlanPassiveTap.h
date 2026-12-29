#pragma once
#include <stdint.h>

namespace CaihongWlanPassive {
constexpr bool emitOn(unsigned pulse) { return pulse == 8 || pulse == 24 || pulse == 40; }

// Pure tap over successful, existing UFS MMIO reads. No read/write callback,
// no second scan, and no inspect-access to S2CR for an invalid entry.
struct Tap {
    uint32_t id0=0, id1=0, id2=0, groups=0, seen=0, pending=UINT32_MAX;
    uint32_t invalid=0, matches=0, root=0, mask=0, type=UINT32_MAX;
    bool done=false, bad=false, target=false;
    static constexpr uint32_t sid=0x1401, rootSid=0x1400;

    void record(unsigned offset, uint32_t word)
    {
        if(done||bad)return;
        if(offset==0x20){id0=word;groups=id0&255;return;}
        if(offset==0x24){id1=word;return;}
        if(offset==0x28){id2=word;return;}
        if(offset>=0x800&&offset<0x800+4*107&&!(offset&3)) {
            const unsigned i=(offset-0x800)/4;
            if(groups!=107||i!=seen||pending!=UINT32_MAX||word==UINT32_MAX){bad=true;return;}
            ++seen;
            if(!(word&0x80000000u)){++invalid;done=seen==groups;return;}
            pending=i;
            const uint32_t compared=~(word>>16)&0x7fff;
            target=!((word^sid)&compared);
            if(!((word^rootSid)&compared))++root;
            if(target){++matches;mask|=(word>>16)&0x7fff;}
            return;
        }
        if(pending!=UINT32_MAX&&offset==0xc00+4*pending) {
            if(word==UINT32_MAX){bad=true;return;}
            if(target)type=(word>>16)&3;
            pending=UINT32_MAX;done=seen==groups;
        }
    }
    bool qualified() const {
        return done&&!bad&&id0==0x4c017e6b&&id1==0x60000047&&id2==0x5111;
    }
};
}
