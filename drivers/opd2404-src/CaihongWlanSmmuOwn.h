// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include "ArmSmmu4KContext.h"

extern "C" volatile uint32_t native_ufs_dpu_state;
namespace CaihongWlanSmmuOwn {
constexpr unsigned ep=0x1401,rc=0x1400,ufs=0x60,usb=0x40;
constexpr unsigned kMaxGroups=107,kBanks=71,kPage=4096,kPages=128;
constexpr unsigned no=UINT32_MAX,valid=UINT32_C(1)<<31, fault=2u<<16;
constexpr unsigned smr(unsigned i){return 0x800+4*i;}
constexpr unsigned s2cr(unsigned i){return 0xc00+4*i;}
constexpr unsigned cbBase(unsigned b){return (kPages+b)*kPage;}
constexpr unsigned validateBit=1;
// ARM_SMMU_CB_FSR_FORMAT is [10:9]. Accept only the two observed formats.
// Any other bit, including unclassified status or an inaccessible read, stops setup.
constexpr bool badFsr(uint32_t v){return v!=0 && v!=0x400;}
static_assert(!badFsr(0x400) && badFsr(0x402) && badFsr(0x80000400) && badFsr(UINT32_MAX));
struct Plan { unsigned slot=no, bank=no, asid=0, live=0, unknownActive=0; unsigned active=0, unreadable=0, control=0; uint32_t originalSmr=0, cr0=0; };
struct Outcome {
    unsigned phase=0,slot=no,bank=no,asid=0,knownLive=0,unknownActive=0;
    unsigned writes=0,retained=0,attached=0,restored=0,error=0;
};
enum {BadProfile=1,NotQuiet,OwnedSid,InvalidGeometry,ExistingActiveContext,NoSlot,NoBank,Changed,
      Encode,Program,Route,Rollback,StaleFault,DisplayConflict};
constexpr bool match(uint32_t m,unsigned sid) {return !((m^sid)&0xffffu&~((m>>16)&0x7fffu));}
static_assert((kPages + kBanks)*kPage <= 0xd0000);

// Use exact, non-EXIDS firmware geometry and the real shared AppsSmmu lock.
// NativeUfs::dpuEnable publishes the cold-bound display after its fault watch.
// Only that exact ASID-zero, TTBR0-only configuration can coexist with USB.
// The display bank is never a candidate, including during shadow validation.
template<class Io>
unsigned plan(Io &io,unsigned usbBank,unsigned usbSlot,Plan &out){
    if(io.read(0x20)!=0x4c017e6b||io.read(0x24)!=0x60000047||io.read(0x28)!=0x5111||
       usbBank>=kBanks||usbSlot>=kMaxGroups)return BadProfile;
    out.cr0=io.read(0);
    if(out.cr0==UINT32_MAX||(out.cr0&9))return InvalidGeometry;
    bool used[kBanks]{};
    unsigned usbSeen=0;
    const bool display=native_ufs_dpu_state==0x80000004u;
    bool displaySeen=false;
    for(unsigned i=0;i<kMaxGroups;++i){
        const uint32_t m=io.read(smr(i));
        if(m==UINT32_MAX)return InvalidGeometry;
        if(!(m&valid)){if(out.slot==no){out.slot=i;out.originalSmr=m;}continue;}
        const uint32_t c=io.read(s2cr(i)); // strictly only after a real valid SMR
        if(c==UINT32_MAX)return InvalidGeometry;
        ++out.live;
        if(match(m,ep)||match(m,rc))return OwnedSid;
        const unsigned type=(c>>16)&3, bank=c&255;
        if(i==usbSlot)usbSeen+=m==(valid|usb)&&type==0&&bank==usbBank;
        if(type==3 || (type==0&&bank>=kBanks))return InvalidGeometry;
        if(display && ((type==0 && bank==4) || match(m,0x1c00) || match(m,0x1c02))){
            constexpr unsigned cb=cbBase(4);
            if(displaySeen || usbBank==4 || m!=0x80021c00u || (c&0x300ffu)!=4 ||
               ((io.read(0x1010)>>16)&3)!=1 || io.read(0x1810)!=1 ||
               (io.read(cb)&~0x1000u)!=0x61 || io.read(cb+0x30)!=0x800020u ||
               (io.read(cb+0x24)>>16) || badFsr(io.read(cb+0x58)))return DisplayConflict;
            used[4]=displaySeen=true;
            continue;
        }
        if(type!=0 || used[bank])continue;
        used[bank]=true;
        const unsigned s=io.read(cbBase(bank));
        if(s==UINT32_MAX)return InvalidGeometry;
        if(s&validateBit){
            // Known native DWC3 context has ASID0 (upper TTBR0/1 words are
            // proved by its installed image). Refuse unknown active context
            // rather than reading its TTBRs or assuming a free namespace.
            if(i!=usbSlot||bank!=usbBank||m!=(valid|usb)||
               (io.read(cbBase(bank)+0x24)>>16)||(io.read(cbBase(bank)+0x2c)>>16))
                ++out.unknownActive;
        }
    }
    if(display!=displaySeen || (display && native_ufs_dpu_state!=0x80000004u))return DisplayConflict;
    if(usbSeen!=1)return BadProfile;
    if(out.unknownActive)return ExistingActiveContext;
    if(out.slot==no)return NoSlot;
    for(unsigned bank=kBanks-1;bank-->1;){
        if(bank==4||used[bank])continue; // preserve display-reserved bank4 and highest firmware bypass bank
        const unsigned ctl=io.read(cbBase(bank));
        if(ctl==UINT32_MAX){++out.unreadable;continue;}
        if(ctl&validateBit){++out.active;continue;}
        // Revalidate the complete disabled control word under the same lock before use.
        out.control=ctl;
        out.bank=bank;out.asid=bank;return 0;  // USB and any verified display use ASID0
    }
    return NoBank;
}

static constexpr unsigned offsets[]={0x10,0x20,0x24,0x28,0x2c,0x30,0x38,0x3c};
template<class Io>
bool sync(Io &io,unsigned cb,Outcome &o){
    io.write(cb+0x610,o.asid);++o.writes; // Only the new WLAN ASID.
    io.write(cb+0x7f0,0);++o.writes;   // TLBSYNC; no change to global SMMU policy
    io.barrier();
    for(unsigned i=0;i<500;++i){const auto st=io.read(cb+0x7f4);
        if(st==UINT32_MAX)return false;
        if((st&1)==0)return true;
        io.pause();
    }
    return false;
}
template<class Io>
bool rw(Io &io,unsigned r,uint32_t v,Outcome &o){
    io.write(r,v);++o.writes;io.barrier();return io.read(r)==v;
}
template<class Io>
bool put(Io &io,unsigned r,uint32_t v,Outcome &o,unsigned reservedOn=0,unsigned reservedOff=0){
    io.write(r,v);++o.writes;io.barrier();
    const auto got=io.read(r);
    if(got==UINT32_MAX)return false;
    const auto diff=v^got;
    return !(diff&~((reservedOn&got)|(reservedOff&v)));
}
// Real MMIO transaction, called just after DWC3 established its own mapping,
// still under the original AppsSmmu lock. No RF, endpoint writes, ATOS or
// BusMaster. Own-slot S2CR is FIRST written only after a real CB exists;
// first readback of it is strictly AFTER our SMR has been published valid.
template<bool contextOnly=false, class Io>
Outcome start(Io &io,unsigned usbBank,unsigned usbSlot,const ArmSmmu4KConfig &cfg,
              const ArmSmmu4KResult &tt,Plan *snapshot=nullptr){
    Outcome o{};
    if(!io.quiet()){o.error=NotQuiet;return o;}
    Plan p{}; o.phase=1;
    const auto e=plan(io,usbBank,usbSlot,p);
    if(snapshot)*snapshot=p;
    o.slot=p.slot;o.bank=p.bank;o.asid=p.asid;o.knownLive=p.live;o.unknownActive=p.unknownActive;
    if(e){o.error=e;return o;}
    const unsigned cb=cbBase(p.bank),cbar=0x1000+4*p.bank,cba2r=0x1800+4*p.bank;
    if(io.read(smr(p.slot))!=p.originalSmr||io.read(cb)!=p.control||io.read(0)!=p.cr0||!io.quiet()){
        o.error=Changed;return o;
    }
    const auto fsr=io.read(cb+0x58);
    if(badFsr(fsr)){o.error=StaleFault;return o;} // do not clear prior or unqualified fault
    ArmSmmu4KContextConfig c{};
    c.lower=&cfg;c.lower_tables=&tt;c.id0=0x4c017e6b;c.id2=0x5111;c.asid=p.asid;c.coherent_walk=1;
    ArmSmmu4KContextImage x{};
    if(ArmSmmu4KEncodeContext(&c,&x)!=ArmSmmu4KSuccess){o.error=Encode;return o;}
    const uint32_t oldBar=io.read(cbar),old2r=io.read(cba2r);
    uint32_t old[8]{};
    for(unsigned i=0;i<8;++i){old[i]=io.read(cb+offsets[i]);if(old[i]==UINT32_MAX){o.error=Changed;return o;}}
    if(oldBar==UINT32_MAX||old2r==UINT32_MAX){o.error=Changed;return o;}
    const uint32_t expect[]={x.tcr2,uint32_t(x.ttbr0),uint32_t(x.ttbr0>>32),uint32_t(x.ttbr1),
                        uint32_t(x.ttbr1>>32),x.tcr,x.mair0,x.mair1};
    // CFRE stays enabled; no CFIE without a separately installed fault IRQ
    // handler, no endpoint traffic in this stage, and no initial stale fault clear.
    const uint32_t ctl=x.sctlr&~(1u<<6);
    bool touchingRoute=false, published=false;
    auto restore=[&](unsigned cause){
        o.error=cause;
        if(!io.quiet()){if(!o.error)o.error=NotQuiet;o.retained=1;return o;} // stop; don't switch a now-live endpoint
        bool clean=true;
        if(touchingRoute){
            const auto now=io.read(smr(p.slot));
            // Do not touch a slot whose live SID changed underneath us.
            if(now!=(valid|ep) && now!=p.originalSmr){o.error=Rollback;o.retained=1;return o;}
            // First block the EP if our match was ever visible. If currently
            // invalid, no S2CR read is permitted and no bus master was ever enabled.
            if(now==(valid|ep)){
                if(!rw(io,s2cr(p.slot),fault,o)){o.error=Rollback;o.retained=1;return o;}
                clean=rw(io,smr(p.slot),p.originalSmr,o);
            } else if(published){o.error=Rollback;o.retained=1;return o;}
        }
        if(!clean||!rw(io,cb,0,o)||!sync(io,cb,o)){o.error=Rollback;o.retained=1;return o;}
        for(unsigned i=0;i<8;++i)clean=rw(io,cb+offsets[i],old[i],o)&&clean;
        clean=rw(io,cba2r,old2r,o)&&rw(io,cbar,oldBar,o)&&clean;
        if(!clean||!sync(io,cb,o)||!rw(io,cb,p.control,o)||!io.quiet()){
            o.error=Rollback;o.retained=1;return o;
        }
        o.restored=1; return o;
    };
    if(!io.quiet()||io.read(smr(p.slot))!=p.originalSmr||io.read(cb)!=p.control||io.read(0)!=p.cr0){
        o.error=Changed;return o;
    }
    o.phase=2;
    // Like DWC3, select AArch64 before programming the already disabled bank.
    if(!rw(io,cba2r,x.cba2r,o)||!rw(io,cbar,x.cbar,o))return restore(Program);
    for(unsigned i=0;i<8;++i)if(!put(io,cb+offsets[i],expect[i],o,i==0?0x60:0))
        return restore(Program); // allow hardware-set TBI bits with 32-bit IOVA
    if(!sync(io,cb,o)||!put(io,cb,ctl,o,0,0x1000)||badFsr(io.read(cb+0x58))||
       io.read(0)!=p.cr0||!io.quiet())return restore(Program);
    if constexpr(contextOnly){
        // No stream may target this context during the restore test.
        if(io.read(smr(p.slot))!=p.originalSmr){o.error=Changed;o.retained=1;return o;}
        return restore(0);
    }
    o.phase=3;touchingRoute=true;
    io.write(s2cr(p.slot),p.bank);++o.writes;io.barrier();
    io.write(smr(p.slot),valid|ep);++o.writes;io.barrier();
    published=io.read(smr(p.slot))==(valid|ep);
    if(!published||io.read(s2cr(p.slot))!=p.bank||
       !(io.read(cb)&validateBit)||badFsr(io.read(cb+0x58))||io.read(0)!=p.cr0||!io.quiet())return restore(Route);
    o.phase=4;o.retained=1;o.attached=1;return o;
}
}
