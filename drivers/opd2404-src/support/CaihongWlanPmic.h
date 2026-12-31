// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "BootResetCore.h"
namespace CaiPmic {
// OPD2404 SIDs B=1 C=2 I=8. Check both LDO page layouts by TYPE.
struct Candidate { unsigned ppid; bool ldo; };
constexpr Candidate pages[]={{0x8a4,false},{0x1cf,true},{0x14e,true},{0x29e,false},
    {0x2a1,false},{0x2c3,true},{0x242,true},{0x29b,false},{0x2aa,false},{0x8c1,true},{0x8c3,true},{0x2c1,true}};
constexpr bool matches(bool ldo,unsigned type){
    return ldo ? type==4 : type==3 || type==0x1c || type==0x21 || type==0x22;
}
static inline int apid(const br_arbiter &arb,unsigned count,unsigned ppid){
    int found=-1;
    if(!count || count>1024)return -1;
    for(unsigned i=0;i<count;++i){
        auto map=arb.core[BR_APID_MAP/4+i];
        if(!map || ((map>>8)&0xfff)!=ppid)continue;
        if((arb.cnfg[BR_CNFG_OWNER/4+i]&7)==arb.ee)return int(i);
        if(found<0)found=int(i);
    }
    return found;
}
}
namespace CaiPmic {
// Retry only a completed, dropped observer transaction. Never resubmit on timeout or denial.
constexpr bool dropped(int rc,unsigned status){
    return rc==2 && (status&(BR_STATUS_DONE|BR_STATUS_ERRORS))==(BR_STATUS_DONE|8u);
}
struct Supply { unsigned ppid, mv; bool ldo; };
constexpr Supply shared[]={{0x1cf,1800,true},{0x2c3,1200,true},{0x2a1,980,false},
    {0x2aa,1900,false},{0x8c1,880,true},{0x8c3,1200,true},{0x2c1,1200,true},{0x29b,1224,false}};
constexpr bool ready(Supply supply,unsigned type,unsigned en,unsigned status,unsigned mv){
    return matches(supply.ldo,type) && en==128 && (status&128) && mv==supply.mv;
}
}
