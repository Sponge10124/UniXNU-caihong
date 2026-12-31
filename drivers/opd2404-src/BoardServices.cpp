#include <kern/clock.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include "ShengAdsp.h"
#include "PadDp.h"
#include "PadPlatformLock.h"
#include <mach/vm_param.h>
// Unified structured observability macros for Stages 1-4.
// One-click disable after live hardware signoff:
//   1. Compile-time: set `#define UNIXNU_FIX_DEBUG_LOG 0` below to strip all
//      normal state-transition logs while keeping FALLBACK / error logs.
//   2. Boot-time: append `unixnu-fix-log=0` to `unixnu.toml` `args` to silence
//      normal `[UniXNU-FIX]` transition logs without recompiling.
#ifndef UNIXNU_FIX_DEBUG_LOG
#define UNIXNU_FIX_DEBUG_LOG 1
#endif

extern "C" __attribute__((noinline)) bool unixnu_fix_log_enabled(void) {
#if UNIXNU_FIX_DEBUG_LOG
    static int sCached = -1;
    int cur = __atomic_load_n(&sCached, __ATOMIC_RELAXED);
    if (cur < 0) {
        unsigned flag = 1u;
        PE_parse_boot_argn("unixnu-fix-log", &flag, sizeof(flag));
        cur = (flag != 0u) ? 1 : 0;
        __atomic_store_n(&sCached, cur, __ATOMIC_RELAXED);
    }
    return cur != 0;
#else
    return false;
#endif
}

#define UNIXNU_FIX_LOG(stage_str, mod_str, fmt, ...) \
    do { \
        if (unixnu_fix_log_enabled()) { \
            IOLog("[UniXNU-FIX][" stage_str "][" mod_str "] " fmt "\n", ##__VA_ARGS__); \
        } \
    } while (0)

#define UNIXNU_FIX_FALLBACK(stage_str, mod_str, site_str, fmt, ...) \
    do { \
        IOLog("[UniXNU-FIX][" stage_str "][" mod_str "] FALLBACK " site_str " " fmt "\n", ##__VA_ARGS__); \
    } while (0)

extern uint64_t r5_gPhysBase __asm__("_gPhysBase");
extern uint64_t r5_gPhysSize __asm__("_gPhysSize");
extern uintptr_t r5_physmap_base __asm__("_physmap_base");
extern uintptr_t r5_physmap_end __asm__("_physmap_end");
extern uint32_t r5_vm_comp_limit __asm__("_vm_compression_limit");
extern kmod_info_t g_kernel_kmod_info;
extern "C" {
void opd2404_audio_start();
void opd2404_sensors_start();
void opd2404_backlight_service_start();
void opd2404_iris33_start(uintptr_t);
unsigned opd2404_iris33_report(char *, size_t);
extern volatile int appsync_mount_stages[4], appsync_mount_status[4];
extern volatile uint32_t native_aes_registered, native_aes_fairplay_key_uses, native_aes_uid_key_uses, native_aes_unsupported_key, native_aes_last_unsupported_selector;
void light_init() __asm__("__GLOBAL__sub_I_PadBacklightService.cpp");
extern volatile int32_t opd2404_backlight_service_stats[8];
bool cai_radio_owned();
}
static bool enabled(const char *key) {
    unsigned v=0;
    return PE_parse_boot_argn(key,&v,sizeof v) && v==1;
}
extern "C" void sheng_backlight_probe() {
    if(!enabled("cai-bl")) return;
    auto token=OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if(!token)return;
    light_init();
    if(OSMetaClass::postModLoad(token))return;
    opd2404_backlight_service_start();
    IOLog("cai-bl: stage=%d level=%d\n",opd2404_backlight_service_stats[0],opd2404_backlight_service_stats[7]);
}
// No DisplayPort or analog USB switch provider in this iPadOS collection.
bool opd2404_dp_audio_is_available(){return false;}
bool opd2404_dp_audio_prepare(uint32_t){return false;}
void opd2404_dp_audio_shutdown(){}
void opd2404_dp_get_identity(char[4],uint16_t*,uint8_t*,uint8_t*,char[16]){}
bool opd2404_wcd_usbss_set_audio(bool,bool){return false;}
struct Port {
    ShengAdspChannel *channel;
    ShengAdspClient client;
    void *context;
    unsigned up;
    void attach(const char *name,unsigned bytes,unsigned count,decltype(client.state) state,decltype(client.receive) rx,void *ctx){
        client={state,rx};context=ctx;
        const ShengAdspClient ops={
            [](void *p,int on){
                Port &s=*static_cast<Port*>(p);
                __atomic_store_n(&s.up,unsigned(on),__ATOMIC_RELEASE);
                if(s.client.state)s.client.state(s.context,on);
            },
            [](void *p,const uint8_t *data,uint32_t n){
                Port &s=*static_cast<Port*>(p);
                s.client.receive(s.context,data,n);
            }};
        auto c=sheng_adsp_channel(name,bytes,count,0,&ops,this);
        __atomic_store_n(&channel,c,__ATOMIC_RELEASE);
        IOLog("cai-adsp: channel=%s registered=%u\n",name,c!=nullptr);
    }
    int send(const void *data,uint32_t n){
        auto c=__atomic_load_n(&channel,__ATOMIC_ACQUIRE);
        return c?sheng_adsp_send(c,static_cast<const uint8_t*>(data),n):-1;
    }
};
using State=decltype(ShengAdspClient::state);
using Rx=decltype(ShengAdspClient::receive);
static Port audio,qrtr,rpc;
extern "C" {
void opd2404_adsp_audio_attach(Rx rx,void *ctx){audio.attach("adsp_apps",512,20,nullptr,rx,ctx);}
void opd2404_adsp_qrtr_attach(State st,Rx rx,void *ctx){qrtr.attach("IPCRTR",4096,8,st,rx,ctx);}
void opd2404_adsp_fastrpc_attach(State st,Rx rx,void *ctx){rpc.attach("fastrpcglink-apps-dsp",128,16,st,rx,ctx);}
bool opd2404_adsp_audio_is_ready(){return __atomic_load_n(&audio.up,__ATOMIC_ACQUIRE);}
bool opd2404_adsp_qrtr_is_up(){return __atomic_load_n(&qrtr.up,__ATOMIC_ACQUIRE);}
bool opd2404_adsp_fastrpc_is_up(){return __atomic_load_n(&rpc.up,__ATOMIC_ACQUIRE);}
int opd2404_adsp_audio_send(const void *d,uint32_t n){return audio.send(d,n);}
int opd2404_adsp_qrtr_send(const void *d,uint32_t n){return qrtr.send(d,n);}
int opd2404_adsp_fastrpc_send(const void *d,uint32_t n){return rpc.send(d,n);}
void sheng_audio_probe(){
    if(enabled("cai-audio"))opd2404_audio_start();
}
void sheng_video_probe(){
    if(enabled("opd2404-iris33"))opd2404_iris33_start(0);
}
}
IOLock *padPlatformLock(PadPlatformResource resource)
{
    static IOLock *locks[2];
    IOLock *&lock = locks[static_cast<unsigned>(resource)];
    IOLock *expected = __atomic_load_n(&lock, __ATOMIC_ACQUIRE);
    if (expected) return expected;
    auto *fresh = IOLockAlloc();
    if (!fresh) return nullptr;
    if (__atomic_compare_exchange_n(&lock, &expected, fresh, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return fresh;
    IOLockFree(fresh);
    return expected;
}
extern "C" bool cai_sensors_begin(){
    static bool sMemLogged = false;
    if (!__atomic_exchange_n(&sMemLogged, true, __ATOMIC_RELAXED)) {
        UNIXNU_FIX_LOG("Stage-1", "Memory",
            "XNU phys=0x%llx+0x%llx (%llu MiB) max_mem=%llu actual=%llu physmap=[0x%lx,0x%lx) comp_limit=%u",
            (unsigned long long)r5_gPhysBase, (unsigned long long)r5_gPhysSize,
            (unsigned long long)(r5_gPhysSize >> 20),
            (unsigned long long)max_mem, (unsigned long long)max_mem_actual,
            (unsigned long)r5_physmap_base, (unsigned long)r5_physmap_end,
            r5_vm_comp_limit);
        if (max_mem < 0x200000000ULL) {
            UNIXNU_FIX_FALLBACK("Stage-1", "Memory", "XNU:cai_sensors_begin",
                "active window=%llu MiB (< 8 GiB, running on fallback memory window)",
                (unsigned long long)(max_mem >> 20));
        }
    }
    // Register the GLINK handlers synchronously before the ADSP emits OPEN.
    // opd2404_audio_start is idempotent and defers DMA until WLAN owns its slot.
    sheng_audio_probe();
    if(!enabled("cai-sns"))return false;
    opd2404_sensors_start();
    return true;
}
extern "C" {
int opd2404_fastrpc_stage();
int cai_audio_status();
void cai_sensor_status();
void cai_motion_log();
unsigned native_legacy_refresh_hz();
extern volatile int32_t opd2404_audio_service_stats[8];
extern volatile int native_cryptex_os_status,native_cryptex_os_stage;
extern int cai_bt_status;
extern volatile uint32_t qbt_transport_activity[4];
void cai_check_services();
void cai_service_result(unsigned id,int base,int os,int same,int base_graft,int os_graft){
    IOLog("cai-service: id=%u base=%d os=%d same=%d graft=%d/%d\n",id,base,os,same,base_graft,os_graft);
}
extern unsigned cai_bl_calls,cai_bl_kind;
extern volatile int native_gpu_addon4_stage,native_gpu_addon4_status;
extern volatile uint32_t native_adreno_window_overflow[4][3];
extern unsigned cai_map_rejects[7];
extern volatile uint64_t native_adreno_submit_us[8];
void cai_audio_report();
unsigned native_legacy_prepare_report(char *,unsigned);
extern volatile uint64_t native_adreno_wait_outer[5],native_adreno_fence_wake[8];
void cai_board_status(){
    if (native_cryptex_os_stage==5) cai_check_services();
    IOLog("cai-board: hz=%u bl=%d/%d/%d hw=%d/%d/%d audio=%d/%d rpc=%d cryptex=%d/%d as=%d/%d,%d/%d,%d/%d,%d/%d\n",
        native_legacy_refresh_hz(),opd2404_backlight_service_stats[0],opd2404_backlight_service_stats[1],
        opd2404_backlight_service_stats[2],opd2404_backlight_service_stats[7],
        opd2404_backlight_service_stats[6],opd2404_backlight_service_stats[5],cai_audio_status(),opd2404_audio_service_stats[0],
        opd2404_fastrpc_stage(),native_cryptex_os_stage,native_cryptex_os_status,
        appsync_mount_stages[0], appsync_mount_status[0],
        appsync_mount_stages[1], appsync_mount_status[1],
        appsync_mount_stages[2], appsync_mount_status[2],
        appsync_mount_stages[3], appsync_mount_status[3]);
    static bool loggedAppsyncOnce = false;
    if (!loggedAppsyncOnce) {
        loggedAppsyncOnce = true;
        IOLog("cai-appsync: lib=%d/%d exec=%d/%d helper=%d/%d sb=%d/%d aes=%u fp=%u uid=%u unsup=%u last=%#x\n",
            appsync_mount_stages[0], appsync_mount_status[0],
            appsync_mount_stages[1], appsync_mount_status[1],
            appsync_mount_stages[2], appsync_mount_status[2],
            appsync_mount_stages[3], appsync_mount_status[3],
            native_aes_registered, native_aes_fairplay_key_uses, native_aes_uid_key_uses,
            native_aes_unsupported_key, native_aes_last_unsupported_selector);
    }
}
}
// Low-frequency initialization transitions only. Keep the last stage visible before the next operation.
extern "C" void cai_step(unsigned id, int stage){
    static uint64_t last[3];
    if(id>=3)return;
    static int previous[3];
    if(__atomic_exchange_n(&previous[id],stage,__ATOMIC_RELAXED)==stage)return;
    const uint64_t now=mach_absolute_time();
    const auto prior=__atomic_exchange_n(&last[id],now,__ATOMIC_RELAXED);
    uint64_t ns=0;
    if(prior && now>=prior)absolutetime_to_nanoseconds(now-prior,&ns);
    IOLog("cai-step: id=%u stage=%d prev_us=%llu\n",id,stage,static_cast<unsigned long long>(ns/1000));
}
