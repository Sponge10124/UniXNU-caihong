#include "ContextShadow.h"
#include "CaihongWlanPins.h"
// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <libkern/libkern.h>
#include <kern/task.h>
#include "CaihongWlanDmaPlan.h"
#include "CaihongWlanSmmuOwn.h"
#include <pexpert/pexpert.h>

namespace {
using namespace CaihongWlanDma;
struct Prepared {
    IOBufferMemoryDescriptor *arena,*tables;
    ArmSmmu4KRange *ranges;
    size_t count;
    Plan plan;
    IOMemoryMap *wlanGpio,*resetGpio;

};
static IOBufferMemoryDescriptor *allocate(size_t size,bool contiguous){
    // Exact same-board PadWifiDma allocates non-contiguous wired data memory.
    auto opts=static_cast<IOOptionBits>(kIODirectionInOut)|kIOMemoryMapperNone;
    if(contiguous)opts|=kIOMemoryPhysicallyContiguous;else opts|=kIOMapWriteCombineCache;
    return IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,opts,size,hostAlignment);
}
static bool accessible(IOBufferMemoryDescriptor *p,size_t len){
    return p&&p->getLength()==len&&p->getBytesNoCopy()&&
         !(reinterpret_cast<uintptr_t>(p->getBytesNoCopy())&(page-1));
}
static uint64_t tableSpan(IOBufferMemoryDescriptor *p){
    constexpr auto len=tablePages*page;
    if(!accessible(p,len))return 0;
    uint64_t base=0;
    for(IOByteCount at=0;at<len;){
        IOByteCount step=0;const uint64_t pa=p->getPhysicalSegment(at,&step,kIOMemoryMapperNone);
        if(!at){base=pa;if(!physical(pa,len))return 0;}
        if(pa!=base+at || !step || step>len-at || step%page)return 0;
        at+=step;
    }
    return base;
}
static void releasePins();
static Prepared *lease=nullptr;
static Prepared *activeRadio;
static void destroy(Prepared *p){
    if(p->wlanGpio)p->wlanGpio->release();
    if(p->resetGpio)p->resetGpio->release();
    if(p->tables)p->tables->release();
    if(p->arena)p->arena->release();
    if(p->ranges)IOFreeData(p->ranges,mapPages*sizeof(*p->ranges));
    IOFreeData(p,sizeof(*p));
}
enum StageFailure: int {
    NullHandle=101,NoArena=102,NoTables=103,NoRangeRam=104,ArenaMapping=105,
    TableSpan=106,ArenaSegments=107,BuildStep=120,AuditStep=140
};
}
extern "C" int cai_wlan_prepare_inactive_dma(const CaihongWlanDma::Profile *f,void **staged){
    if(!staged||*staged||!f||!profile(*f))return ArmSmmu4KArgument;
    auto p=static_cast<Prepared *>(IOMallocData(sizeof(Prepared)));
    if(!p)return NullHandle;
    *p={};
    auto fail=[&](int cause){destroy(p);return cause;};
    p->arena=allocate(bytes,false);
    if(!p->arena)return fail(NoArena);
    p->tables=allocate(tablePages*page,true);
    if(!p->tables)return fail(NoTables);
    p->ranges=static_cast<ArmSmmu4KRange *>(IOMallocData(mapPages*sizeof(*p->ranges)));
    if(!p->ranges)return fail(NoRangeRam);
    if(!accessible(p->arena,bytes))return fail(ArenaMapping);
    const auto table=tableSpan(p->tables);
    if(!table)return fail(TableSpan);
    if(!gather([&](uint64_t off,uint64_t &span) {
         IOByteCount len=0;const auto pa=p->arena->getPhysicalSegment(off,&len,kIOMemoryMapperNone);
         span=len;return pa;
       },p->ranges,mapPages,p->count))return fail(ArenaSegments);
    auto *words=static_cast<uint64_t *>(p->tables->getBytesNoCopy());
    bzero(p->arena->getBytesNoCopy(),bytes);bzero(words,tablePages*page);
    auto st=build(*f,table,words,p->ranges,p->count,p->plan);
    if(st!=ArmSmmu4KSuccess)return fail(BuildStep+static_cast<int>(st));
    st=audit(p->plan,words,p->ranges,p->count);
    if(st!=ArmSmmu4KSuccess)return fail(AuditStep+static_cast<int>(st));
    IOLog("cai-wlan-worker: audited MiB=%u leaves=%u tables=%u runs=%u\n",
          unsigned(bytes>>20),unsigned(p->plan.result.leaf_pages),unsigned(p->plan.result.table_pages),unsigned(p->count));
    *staged=p;return ArmSmmu4KSuccess;
}
extern "C" void cai_wlan_release_inactive_dma(void **staged){
    if(!staged||!*staged)return;
    auto p=static_cast<Prepared *>(*staged);
    *staged=nullptr;
    if(p->wlanGpio||p->resetGpio)releasePins();
    if(p!=lease)destroy(p);
}

// 0x15000000 is the *existing* native DWC3-owned mapping. Constructor I/O is
// performed before acquisition of its AppsSmmu lock; commit inherits that lock.
extern "C" bool cai_wlan_early_profile(Profile *);
namespace {
using namespace CaihongWlanSmmuOwn;
Outcome claim{};
CaihongWlanSmmuOwn::Plan snapshot{};
unsigned statReady=0,statPulse=0,oneAttempt=0;
CaiPins::Pin en{},rst{};
unsigned restored=0;
unsigned wlanLow=0, resetLow=0;
extern "C" volatile uint32_t native_touch_frames, native_usb_stats[54];

static void render(unsigned pulse) {
    if(!__atomic_load_n(&statReady,__ATOMIC_ACQUIRE))return;
    const auto &r=claim;
    IOLog("cai-wlan-bank: control=%x active=%u unreadable=%u pulse=%u\n",
        snapshot.control,snapshot.active,snapshot.unreadable,pulse);
    IOLog("cai-wlan-pins: en=%x/%x reset=%x/%x changed=%u/%u restore=%u pulse=%u\n",
        en.ctl,en.io,rst.ctl,rst.io,unsigned(en.changed),unsigned(rst.changed),restored,pulse);
    IOLog("cai-wlan-check: enLow=%u resetLow=%u phase=%u error=%u slot=%u bank=%u asid=%u live=%u unknown=%u mmioWrites=0 shadowWrites=%u retained=%u attached=%u restored=%u latePulse=%u\n",
      wlanLow,resetLow,r.phase,r.error,r.slot,r.bank,r.asid,r.knownLive,r.unknownActive,r.writes,r.retained,r.attached,r.restored,pulse);
}
static void publish(Outcome r) {
    claim=r;__atomic_store_n(&statReady,1u,__ATOMIC_RELEASE);
}
static IOMemoryMap *gpioMap(uint64_t address) {
    auto d=IODeviceMemory::withRange(address,0x1000);
    if(!d)return nullptr;
    auto m=d->map(kIOMapAnywhere|kIOMapInhibitCache);
    d->release();
    return m;
}
static volatile uint32_t *regs(IOMemoryMap *m) {
    return m && m->getLength()==0x1000 ? reinterpret_cast<volatile uint32_t *>(m->getVirtualAddress()):nullptr;
}
static void releasePins() {
    if(!en.reg&&!rst.reg)return;
    const bool a=en.restore(),b=rst.restore();
    restored=a&&b;
    en.reg=rst.reg=nullptr;
}
struct Port : ContextShadow {
    using ContextShadow::ContextShadow;
    bool quiet(){return en.low()&&rst.low();}
};
}
extern "C" void *cai_wlan_claim_prepare(void) {
    unsigned opt=0;
    if(!PE_parse_boot_argn("cai-wlan-prep",&opt,sizeof opt)||opt!=1||
       __atomic_exchange_n(&oneAttempt,1u,__ATOMIC_ACQ_REL))return nullptr;
    Profile f{};
    if(!cai_wlan_early_profile(&f)||!profile(f)){Outcome r{};r.error=BadProfile;publish(r);return nullptr;}
    void *buf=nullptr;
    const int status=cai_wlan_prepare_inactive_dma(&f,&buf);
    if(status||!buf){Outcome r{};r.error=1000u+static_cast<unsigned>(status);publish(r);return nullptr;}
    auto p=static_cast<Prepared *>(buf);
    auto *tables=static_cast<uint8_t *>(p->tables->getBytesNoCopy());
    for(size_t i=0;i<tablePages*page;i+=64)
        __asm__ volatile("dc cvac, %0" :: "r"(tables+i) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
    return p;
}
extern "C" bool cai_wlan_hold_pins(void *opaque) {
    auto p=static_cast<Prepared *>(opaque);
    p->wlanGpio=gpioMap(0x0f110000);p->resetGpio=gpioMap(0x0f15e000);
    const bool a=en.sample(regs(p->wlanGpio)),b=rst.sample(regs(p->resetGpio));
    const bool ready=a&&b&&rst.hold()&&en.hold();
    wlanLow=en.low();resetLow=rst.low();
    if(!ready||!wlanLow||!resetLow){
        releasePins();Outcome r{};r.error=NotQuiet;publish(r);return false;
    }
    return true;
}
extern "C" void cai_wlan_claim_commit_prepared(void *opaque,volatile uint32_t *smmu,
                                                unsigned usbBank,unsigned usbSlot){
    auto p=static_cast<Prepared *>(opaque);
    if(!p||!smmu)return;
    Port io(smmu);
    const auto o=start<true>(io,usbBank,usbSlot,p->plan.config,p->plan.result,&snapshot);
    // A failed simulation is not evidence of a hardware restore.
    if(o.retained)lease=p;
    releasePins();
    publish(o);
}
static unsigned lastStep;
static void markStep(unsigned step){
    __atomic_store_n(&lastStep,step,__ATOMIC_RELEASE);
    __asm__ volatile("dmb sy" ::: "memory");
}
extern "C" void cai_wlan_claim_late_publish(void){
    if(statPulse>=100)return;
    const auto p=++statPulse;
    if(p==1||p%8==0){
        IOLog("cai-wlan-worker: pulse=%u irq=%u frames=%u ready=%u\n",p,native_usb_stats[11],
              native_touch_frames,__atomic_load_n(&statReady,__ATOMIC_ACQUIRE));
        IOLog("cai-wlan-worker: step=%x\n",__atomic_load_n(&lastStep,__ATOMIC_ACQUIRE));
        render(p);
    }
}

namespace {
struct LivePort {
    volatile uint32_t *base;
    volatile uint32_t *enable;
    volatile uint32_t *reset;
    bool quiet() const {
        return (enable[0]&0x23c)==0x200 && (reset[0]&0x23c)==0x200 &&
               !(enable[1]&3) && !(reset[1]&3);
    }
    uint32_t read(unsigned off) const {
        markStep(0x100000|off);
        return off<0xd0000 && !(off&3) ? base[off/4] : UINT32_MAX;
    }
    void write(unsigned off,uint32_t value){
        markStep(0x200000|off);
        if(!(off&3) && off<0xd0000 && (off>=0x1000 || off==CaihongWlanSmmuOwn::smr(snapshot.slot) ||
            off==s2cr(snapshot.slot)))base[off/4]=value;
    }
    void barrier(){__asm__ volatile("dsb sy" ::: "memory");}
    void pause(){IODelay(1);}
};
}
extern "C" bool cai_wlan_attach_late(void *opaque,volatile uint32_t *smmu,
        unsigned usbBank,unsigned usbSlot,Outcome *out){
    auto p=static_cast<Prepared *>(opaque);
    if(!p || !smmu || !out || lease || !restored || claim.error || !claim.restored ||
        claim.phase!=2 || snapshot.slot!=2 || snapshot.bank!=68)return false;
    markStep(1);
    auto epin=regs(p->wlanGpio),rpin=regs(p->resetGpio);
    CaiPins::Pin power{},reset{};
    if(!power.sample(epin)||!reset.sample(rpin))return false;
    markStep(2);
    LivePort io{smmu,epin,rpin};
    CaihongWlanSmmuOwn::Plan check{};
    out->error=NotQuiet;
    if(reset.hold() && power.hold() && !(out->error=plan(io,usbBank,usbSlot,check)) &&
       check.slot==snapshot.slot && check.bank==snapshot.bank && check.control==snapshot.control &&
       check.originalSmr==snapshot.originalSmr && check.cr0==snapshot.cr0){
        *out=start<false>(io,usbBank,usbSlot,p->plan.config,p->plan.result);
        if(out->retained)lease=p;
    }
    if(!out->phase && !out->error)out->error=Changed;
    markStep(3);
    const bool a=power.restore(),b=reset.restore();
    if(!(a && b && out->attached && out->retained && !out->error))return false;
    __atomic_store_n(&activeRadio,p,__ATOMIC_RELEASE); return true;
}
extern "C" uint8_t *cai_wlan_arena(){
    Prepared *p=__atomic_load_n(&activeRadio,__ATOMIC_ACQUIRE);
    return p && p==lease ? static_cast<uint8_t *>(p->arena->getBytesNoCopy()) : nullptr;
}
