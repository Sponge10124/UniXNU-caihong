// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include "BootResetCore.h"
#ifdef OPD_KEYS_009
#include "OpdButtonSamples.h"
#if OPD_RUNTIME_016
#include <kern/clock.h>
#endif
extern "C" { volatile uint32_t opd_key_flow[7]; }
#endif

// State (off, starting, polling, start failed, read failed), debounced
// changes, last stable mask, total failed samples. Independent of HID matching.
extern "C" { volatile uint32_t cai_key_stats[4]; }
enum { KeysOff, KeysStarting, KeysPolling, KeysStartFailed, KeysReadFailed };

#ifndef CAIHONG_BUTTONS_ONLY
#include "CaihongWlanPmic.h"
struct CaiButtons {
    unsigned sent=0;
    unsigned errors=0;
    template<class Volume,class Keys>
    int update(unsigned now,bool dedicated,Volume volume,Keys keys) {
        const unsigned changed=now^sent;
        if(!changed)return 0;
        if(!dedicated){keys(now);sent=now;return 0;}
        if(changed&2u){
            keys(now&2u);
            sent=(sent&~2u)|(now&2u);
        }
        if(changed&12u){
            int rc=volume((now&4u)!=0,(now&8u)!=0);
            if(rc){++errors;return rc;}
        }
        errors=0;
        sent=now;
        return 0;
    }
};

extern "C" bool cai_volume_ready();
extern "C" int opd2404_volume_keys_send(bool,bool);
extern "C" void sheng_bluetooth_probe();
extern "C" void opd2404_haptics_start();
extern "C" unsigned opd2404_haptics_report(char *,size_t);
extern "C" uint32_t cai_touch_metrics[14],cai_pen_metrics[3];
extern "C" void opd2404_pen_stats(unsigned *,unsigned *);
extern "C" bool cai_pen_ready();
extern "C" unsigned opd2404_pogo_report(char *,size_t);
extern "C" uint32_t cai_touch_irqs();

extern "C" {
extern volatile uint32_t native_touch_frames, native_touch_valid, native_touch_hid_reports,
    native_touch_loop_step, native_touch_stage_done, native_usb_stats[];
extern volatile int native_touch_error;
}
#endif
namespace {
// Caihong DT maps RESIN to KEY_VOLUMEUP and active-low PM8550 GPIO6 to KEY_VOLUMEDOWN.
constexpr unsigned report(unsigned pon, unsigned gpio) {
    return ((pon & 0x80) ? 2u : 0u) | ((pon & 0x40) ? 4u : 0u) | ((gpio & 1) ? 0u : 8u);
}
static_assert(report(0,1)==0 && report(0x80,1)==2 && report(0x40,1)==4 && report(0,0)==8 && report(0xc0,0)==14);
#ifdef OPD_KEYS_009
using Sink = int (*)(void *, uint32_t);
#else
using Sink = void (*)(void *, uint32_t);
#endif
Sink sink;
void *context;

#if OPD_RUNTIME_016 && defined(OPD_KEYS_009)
// Keep SPMI and HID delivery on the original worker. The existing slow HID
// timer can wake a missed deadline but never reads the bus or sends a key.
enum KeyPollPhase : uint32_t { KeyIdle, KeyWaiting, KeyPon, KeyGpio, KeyDispatch };
uint32_t keyPhase, keyEvent, keyPrevious, keyStalls, keyWakeups;
bool keyObserved;
void keyMark(KeyPollPhase phase) {
    __atomic_store_n(&keyPhase, uint32_t(phase), __ATOMIC_RELEASE);
}
void keyWait(unsigned ms) {
    uint64_t deadline = 0;
    clock_interval_to_deadline(ms, kMillisecondScale, &deadline);
    keyMark(KeyWaiting);
    if (assert_wait_deadline((event_t)&keyEvent, THREAD_UNINT, deadline) == THREAD_WAITING)
        thread_block(THREAD_CONTINUE_NULL);
    keyMark(KeyPon);
}
#endif

struct Window {
    IOMemoryMap *map;
    volatile uint32_t *va;
    Window(uint64_t address, unsigned bytes) {
        auto memory=IODeviceMemory::withRange(address,bytes);
        map=memory ? memory->map(kIOMapAnywhere|kIOMapInhibitCache) : nullptr;
        if(memory) memory->release();
        va=map && map->getLength()>=bytes ? reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress()) : nullptr;
    }
    ~Window(){if(map) map->release();}
};
#ifndef CAIHONG_BUTTONS_ONLY
void surveyWlan(const br_arbiter &arb,unsigned count,volatile uint32_t *obs){
    unsigned prep=0;
    if(!PE_parse_boot_argn("cai-wlan-prep",&prep,sizeof prep) || prep!=1)return;
    for(const auto &page:CaiPmic::pages){
        int id=CaiPmic::apid(arb,count,page.ppid);
        uint8_t type=0,st=0,en=0,mode=0,lo=0,hi=0;
        auto read=[&](uint8_t reg,uint8_t &v){return !br_read8(obs,&arb,id,reg,&v);};
        bool ok=id>=0 && read(4,type) && CaiPmic::matches(page.ldo,type) && read(8,st) &&
            read(0x46,en) && read(0x45,mode) && read(0x40,lo) && read(0x41,hi);
        IOLog("cai-wlan-worker: spmi ppid=%x apid=%d type=%x ok=%u status=%x en=%x mode=%x mv=%u\n",
            page.ppid,id,type,ok,st,en,mode,lo+(hi<<8));
    }
}
#endif
void pollButtons() {
    Window core(0xc400000,0x3000), cfg(0xc42d000,0x4000);
    if(!core.va || !cfg.va){IOLog("cai-keys: no arbiter\n");return;}
    br_arbiter arb{core.va,cfg.va,0};
    auto version=core.va[0], count=core.va[BR_FEATURES/4]&BR_FEATURES_APIDS_MASK;
    if(version<BR_VERSION_V7_MIN || version>=BR_VERSION_V8_MIN || !count || count>1024){
        IOLog("cai-keys: unsupported arbiter %x count=%u\n",version,count);return;
    }
    int pon=-1,gpio=-1;
    for(unsigned i=0;i<count;++i){
        unsigned entry=core.va[BR_APID_MAP/4+i];
        if(!(entry&(1u<<24)) || (cfg.va[BR_CNFG_OWNER/4+i]&7)!=arb.ee)continue;
        if(((entry>>8)&0xfff)==0x013)pon=static_cast<int>(i);
        if(((entry>>8)&0xfff)==0x18d)gpio=static_cast<int>(i);
    }
    IOLog("cai-keys: APIDs %d/%d\n",pon,gpio);
    if(pon<0 || gpio<0)return;
    Window obs(0xc440000,(count*BR_OBS_APID_STRIDE+4095)&~4095u);
    if(!obs.va){IOLog("cai-keys: no observer\n");return;}
#ifdef OPD_KEYS_009
    OpdButtonSamples samples;
    cai_key_stats[0]=KeysPolling;
    for (;;) {
#if OPD_RUNTIME_016
        keyWait(samples.failures[0]>=16 && samples.failures[1]>=16 ? 100 : 10);
#else
        IOSleep(samples.failures[0]>=16 && samples.failures[1]>=16 ? 100 : 10);
#endif
        uint8_t a=0,b=0;
        const bool ponOK=!br_read8(obs.va,&arb,pon,0x10,&a) && a!=255;
#if OPD_RUNTIME_016
        keyMark(KeyGpio);
#endif
        const bool gpioOK=!br_read8(obs.va,&arb,gpio,0x10,&b) && b!=255;
#if OPD_RUNTIME_016
        keyMark(KeyDispatch);
        __atomic_add_fetch(&opd_key_flow[0],1u,__ATOMIC_RELEASE);
#else
        opd_key_flow[0]=opd_key_flow[0]+1;
#endif
        if (!ponOK) opd_key_flow[1]=opd_key_flow[1]+1;
        if (!gpioOK) opd_key_flow[2]=opd_key_flow[2]+1;
        if (!ponOK || !gpioOK) cai_key_stats[3]=cai_key_stats[3]+1;
        cai_key_stats[0]=(ponOK && gpioOK) ? KeysPolling : KeysReadFailed;
        samples.sample(report(a,b),unsigned(ponOK) | (unsigned(gpioOK)<<1));
        if (samples.stable!=cai_key_stats[2]) {
            cai_key_stats[2]=samples.stable;
            cai_key_stats[1]=cai_key_stats[1]+1;
        }
        auto fn=__atomic_load_n(&sink,__ATOMIC_ACQUIRE);
        opd_key_flow[3]=fn!=nullptr;
        if (fn && samples.sent!=samples.stable) {
            opd_key_flow[4]=opd_key_flow[4]+1;
            const int rc=samples.deliver([&](unsigned mask){return fn(context,mask);});
            opd_key_flow[5]=static_cast<unsigned>(rc);
            if (!rc) {
                opd_key_flow[6]=opd_key_flow[6]+1;
                IOLog("cai-keys: report=%u\n",samples.sent);
            }
        }
    }
#else
    unsigned previous=~0u,errors=0;
#ifdef CAIHONG_BUTTONS_ONLY
    unsigned sent=0;
#else
    CaiButtons keys;unsigned tick=0;
#endif
    cai_key_stats[0]=KeysPolling;
    // shortcut: sample observer status until Caihong's shared PDC IRQ ownership is verified.
    for(;;){
        IOSleep(16);
        uint8_t a=0,b=0;
        if(br_read8(obs.va,&arb,pon,0x10,&a)||br_read8(obs.va,&arb,gpio,0x10,&b)||a==255||b==255){
            cai_key_stats[3]=cai_key_stats[3]+1;
            cai_key_stats[0]=KeysReadFailed;
            if(errors<8 && ++errors==8) IOLog("cai-keys: SPMI read failed, backing off\n");
            if(errors>=8) IOSleep(250);
            previous=~0u;continue;
        }
        if(errors==8) IOLog("cai-keys: SPMI read recovered\n");
        if(errors)cai_key_stats[0]=KeysPolling;
        errors=0;
        unsigned now=report(a,b);
        auto fn=__atomic_load_n(&sink,__ATOMIC_ACQUIRE);
        if(now==previous && now!=cai_key_stats[2]){
            cai_key_stats[2]=now;
            cai_key_stats[1]=cai_key_stats[1]+1;
        }
#ifdef CAIHONG_BUTTONS_ONLY
        // Report 2 carries all three keys. Keep a held change pending until
        // NativeHidInput registers its sink, even if it starts after polling.
        if(fn && now==previous && now!=sent){
            fn(context,now);
            sent=now;
            IOLog("cai-keys: report=%u\n",now);
        }
#else
        if(++tick%625==1)
            IOLog("cai-keys: tick=%u irq=%u frames=%u valid=%u hid=%u stage=%u loop=%u err=%d sink=%u\n",
                tick,native_usb_stats[11],native_touch_frames,native_touch_valid,native_touch_hid_reports,
                native_touch_stage_done,native_touch_loop_step,native_touch_error,fn!=nullptr);
        if(tick%625u==1u) {
            uint32_t m[14];
            for(unsigned j=0;j<14;++j) m[j]=__atomic_load_n(&cai_touch_metrics[j],__ATOMIC_RELAXED);
            char pogo[512]{};
            if(opd2404_pogo_report(pogo,sizeof(pogo))) IOLog("cai-cover: %s\n",pogo);
            unsigned reports=0,errs=0;
            opd2404_pen_stats(&reports,&errs);
            IOLog("cai-pen: hid=%u ext=%u fallback=%u packets=%u sent=%u err=%u\n",
                unsigned(cai_pen_ready()),__atomic_load_n(&cai_pen_metrics[0],__ATOMIC_RELAXED),
                __atomic_load_n(&cai_pen_metrics[1],__ATOMIC_RELAXED),__atomic_load_n(&cai_pen_metrics[2],__ATOMIC_RELAXED),reports,errs);
            IOLog("cai-touch: irq=%u bus=%u empty=%u hb=%u wdt=%u reload=%u/%u bad=%u/%u strict=%u sent=%u fail=%u rc=%x retry=%u\n",
                cai_touch_irqs(),m[0],m[1],m[2],m[3],m[4],m[5],m[6],m[7],m[8],m[9],m[10],m[11],m[13]);
        }

        if(fn && now==previous && now!=keys.sent){
            const bool separate=cai_volume_ready();
            const int rc=keys.update(now,separate,opd2404_volume_keys_send,[&](unsigned mask){fn(context,mask);});
            if(!rc || keys.errors==1 || keys.errors%64==0)
                IOLog("cai-keys: report=%u volume=%u rc=%d retries=%u\n",now,separate,rc,keys.errors);
        }
        if (tick==315u) {
            opd2404_haptics_start();
            char status[320]={};
            if (opd2404_haptics_report(status,sizeof(status))) IOLog("cai-hap: %s",status);
        }
        if(tick==3751 && native_touch_stage_done==4 && !native_touch_error && native_usb_stats[11])
            surveyWlan(arb,count,obs.va);
#endif
        previous=now;
    }
#endif
}
void buttonsThread(void *,wait_result_t){
    pollButtons();
    // The polling loop only returns if initialization failed.
    cai_key_stats[0]=KeysStartFailed;
    thread_terminate(current_thread());
}
}
#if OPD_RUNTIME_016 && defined(OPD_KEYS_009)
#if OPD_RUNTIME_039
extern "C" uint32_t opd_key_phase039() {
    return __atomic_load_n(&keyPhase,__ATOMIC_ACQUIRE);
}
#endif
extern "C" void opd_buttons_watch_016() {
    // Called at the existing 1 s cadence by the single button HID service.
    // No waits, allocations or nested HID actions here, including during a
    // power transition. Ignore the first check and normal counter rollover.
    const uint32_t phase=__atomic_load_n(&keyPhase,__ATOMIC_ACQUIRE);
    if (phase==KeyIdle) return;
    const uint32_t polls=__atomic_load_n(&opd_key_flow[0],__ATOMIC_ACQUIRE);
    const uint32_t previous=keyPrevious;
    keyPrevious=polls;
    if (!keyObserved || previous!=polls) {
        keyObserved=true;
        if (keyStalls)
            IOLog("cai-key-watch: phase=%u polls=%u stalled=0 wakes=%u\n",phase,polls,keyWakeups);
        keyStalls=0;
        return;
    }
    ++keyStalls;
    if (phase==KeyWaiting && __atomic_load_n(&keyPhase,__ATOMIC_ACQUIRE)==KeyWaiting &&
        __atomic_load_n(&opd_key_flow[0],__ATOMIC_ACQUIRE)==polls) {
        thread_wakeup((event_t)&keyEvent);
        ++keyWakeups;
    }
    if (keyStalls==1 || !(keyStalls%30u))
        IOLog("cai-key-watch: phase=%u polls=%u stalled=%u wakes=%u\n",phase,polls,keyStalls,keyWakeups);
}
#endif
extern "C" void native_buttons_set_sink(Sink fn,void *ctx){
    context=ctx;
    __atomic_store_n(&sink,fn,__ATOMIC_RELEASE);
}
extern "C" void sheng_buttons_probe(){
#ifdef CAIHONG_BUTTONS_ONLY
    unsigned enabled=0;
    if(!PE_parse_boot_argn("buttons",&enabled,sizeof(enabled)) || enabled!=1)return;
#endif
    uint32_t expected=KeysOff;
    if(!__atomic_compare_exchange_n(&cai_key_stats[0],&expected,KeysStarting,false,
                                    __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return;
    thread_t thread=nullptr;
    if(kernel_thread_start(buttonsThread,nullptr,&thread)==KERN_SUCCESS)thread_deallocate(thread);
    else {
        cai_key_stats[0]=KeysStartFailed;
        IOLog("cai-keys: no thread\n");
    }
}

#ifndef CAIHONG_BUTTONS_ONLY
extern "C" bool cai_wlan_bb_check(unsigned phase){
    Window core(0xc400000,0x3000),cfg(0xc42d000,0x4000);
    if(!core.va || !cfg.va)return false;
    br_arbiter arb{core.va,cfg.va,0};
    auto version=core.va[0],count=core.va[BR_FEATURES/4]&BR_FEATURES_APIDS_MASK;
    if(version<BR_VERSION_V7_MIN || version>=BR_VERSION_V8_MIN || !count || count>1024)return false;
    Window obs(0xc440000,(count*BR_OBS_APID_STRIDE+4095)&~4095u);
    if(!obs.va)return false;
    auto sample=[&](int id,uint8_t reg,uint8_t &value){
        for(unsigned n=0;n<2;++n){
            int rc=br_read8(obs.va,&arb,id,reg,&value);
            if(!rc)return true;
            unsigned status=obs.va[(id*BR_OBS_APID_STRIDE+BR_STATUS)/4];
            IOLog("cai-wlan-worker: spmi error phase=%u id=%d reg=%x rc=%d status=%x try=%u\n",phase,id,reg,rc,status,n+1);
            if(n || !CaiPmic::dropped(rc,status))return false;
            IODelay(20);
        }
        return false;
    };
    if(phase==0 || phase==2 || phase==4)for(auto rail:CaiPmic::shared){
        int id=CaiPmic::apid(arb,count,rail.ppid);
        uint8_t type=0,st=0,en=0,lo=0,hi=0;
        auto read=[&](uint8_t r,uint8_t &v){return sample(id,r,v);};
        if(id<0 || !read(4,type) || !read(8,st) || !read(0x46,en) ||
           !read(0x40,lo) || !read(0x41,hi))return false;
        if(!CaiPmic::ready(rail,type,en,st,unsigned(lo)+(unsigned(hi)<<8))){
            IOLog("cai-wlan-worker: shared mismatch ppid=%x phase=%u id=%d type=%x st=%x en=%x mv=%u\n",rail.ppid,phase,id,type,st,en,unsigned(lo)+(unsigned(hi)<<8));
            return false;
        }
    }
    unsigned mv[2]{},enable[2]{},status[2]{};
    for(unsigned i=0;i<2;++i){
        int id=CaiPmic::apid(arb,count,i?0x29e:0x8a4);
        uint8_t type=0,st=0,en=0,lo=0,hi=0;
        auto get=[&](uint8_t r,uint8_t &v){return sample(id,r,v);};
        if(id<0 || !get(4,type) || type!=0x1c || !get(0x46,en) ||
           !get(8,st) || !get(0x40,lo) || !get(0x41,hi))return false;
        enable[i]=en;status[i]=st;mv[i]=unsigned(lo)+(unsigned(hi)<<8);
    }
    const bool on=phase==2, original=phase==0 || phase==4;
    IOLog("cai-wlan-worker: pair phase=%u en=%x/%x st=%x/%x mv=%u/%u\n",phase,enable[0],enable[1],status[0],status[1],mv[0],mv[1]);
    for(unsigned i=0;i<2;++i)
        if(enable[i]!=(on?128u:0u) || (on ? !(status[i]&128) : status[i]!=3))return false;
    return original ? mv[0]==852 && mv[1]==852 : mv[0]==940 && mv[1]==976;
}

#include "CaihongWlanPins.h"
extern "C" bool cai_radio_owned();
extern "C" bool cai_wlan_pair_test(bool (*run)(volatile uint32_t *,volatile uint32_t *)){
    Window pins(0xf110000,16384),link(0xf15e000,12288);
    CaiPins::Pin en{},rst{};
    if(!pins.va || !link.va || (pins.va[1025]&3) || (pins.va[3073]&3) ||
       !en.sample(pins.va) || !rst.sample(link.va))return false;
    bool ok=rst.hold() && en.hold() && rst.low() && en.low() && run(pins.va,link.va);
    if(ok && cai_radio_owned()){sheng_bluetooth_probe();return true;}
    bool a=en.restore(), b=rst.restore();
    IOLog("cai-wlan-worker: pair pins=%u/%u\n",a,b);
    return ok && a && b;
}
#endif
