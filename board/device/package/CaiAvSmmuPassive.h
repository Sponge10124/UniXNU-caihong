// SPDX-License-Identifier: BSD-2-Clause-Patent
// AUD ion/KTZ DMA: observer only on the existing successful UFS planner reads.
// No MMIO interface, extra read, scan, branch enable, assignment, context write,
// public address or fault suppression. Neither absence nor type grants ownership.
#pragma once
#include <stdint.h>
namespace cai_av_dma {
constexpr unsigned kGroups=107;
constexpr uint16_t kSids[]={0x1001,0x1081,0x1061,0x00b6};
struct Route {
    unsigned count=0,type=UINT32_MAX,bank=UINT32_MAX;
    uint32_t descriptor=0;
};
struct Profile {
    uint32_t id0,id1,id2,seen;
    Route routes[4];
};
struct PassiveTap {
    uint32_t id0=0,id1=0,id2=0,seen=0,pending=UINT32_MAX,inScope=0,raw=0;
    Route routes[4]{};
    bool done=false,bad=false;
    void record(unsigned off,uint32_t value){
        if(done||bad)return;
        if(off==0x20){id0=value;return;}
        if(off==0x24){id1=value;return;}
        if(off==0x28){id2=value;return;}
        if(off>=0x800&&off<0x800+4*kGroups&&!(off&3)){
            const uint32_t idx=(off-0x800)/4;
            if((id0&255)!=kGroups||idx!=seen||pending!=UINT32_MAX||value==UINT32_MAX){bad=true;return;}
            ++seen;
            if(!(value&0x80000000u)){done=seen==kGroups;return;}
            pending=idx;raw=value;inScope=0;
            const uint32_t compare=~(value>>16)&0x7fff;
            for(unsigned i=0;i<4;i++)if(!((value^kSids[i])&compare))inScope|=1u<<i;
            return;
        }
        if(pending!=UINT32_MAX&&off==0xc00+4*pending){
            if(value==UINT32_MAX){bad=true;return;}
            for(unsigned i=0;i<4;i++)if(inScope&(1u<<i)){
                auto &r=routes[i];
                ++r.count;
                if(r.count==1){r.type=(value>>16)&3u;r.bank=value&255;r.descriptor=raw;}
                else {r.type=r.bank=UINT32_MAX;r.descriptor=0;} // duplicate match is intrinsically ambiguous
            }
            pending=UINT32_MAX;done=seen==kGroups;
        }
    }
    Profile profile() const {return {id0,id1,id2,seen,{routes[0],routes[1],routes[2],routes[3]}};}
    bool qualified()const{
        return done&&!bad&&id0==0x4c017e6b&&id1==0x60000047&&id2==0x5111;
    }
};
}

