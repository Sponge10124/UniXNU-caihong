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
#if OPD_RUNTIME_039
#include "OpdStall039.h"
extern "C" {
extern volatile uint32_t armcpu_core_timer[8], armcpu_core_sgi[8], sheng_idle_enter[8];
extern volatile uint32_t opd_key_flow[7];
uint32_t opd_key_phase039();
}

static void opdStallReport039() {
    using namespace OpdStall039;
    static Monitor monitor{};
    Sample sample{}, delta;
    sample.phase = opd_key_phase039();
    sample.polls = __atomic_load_n(&opd_key_flow[0], __ATOMIC_ACQUIRE);
    for (unsigned i = 0; i < cores; ++i) {
        sample.timer[i] = __atomic_load_n(&armcpu_core_timer[i], __ATOMIC_RELAXED);
        sample.ipi[i] = __atomic_load_n(&armcpu_core_sgi[i], __ATOMIC_RELAXED);
        sample.idle[i] = __atomic_load_n(&sheng_idle_enter[i], __ATOMIC_RELAXED);
    }
    const unsigned windows = monitor.observe(sample, delta);
    if (!windows) return;
    IOLog("cai-stall39: windows=%u polls=%u phase=%u\n", windows, delta.polls, delta.phase);
    auto row = [](const char *name, const uint32_t *v) {
        IOLog("cai-stall39: %s=%u/%u/%u/%u/%u/%u/%u/%u\n", name,
              v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
    };
    row("timer", delta.timer);
    row("ipi", delta.ipi);
    row("idle", delta.idle);
}
#endif
extern kmod_info_t g_kernel_kmod_info;
extern "C" {
void opd2404_audio_start();
void opd2404_sensors_start();
void opd2404_backlight_service_start();
void opd2404_iris33_start(uintptr_t);
unsigned opd2404_iris33_report(char *, size_t);
extern volatile int appsync_mount_stages[4], appsync_mount_status[4];
extern volatile uint32_t appsync_trust_stats[4] __attribute__((weak_import));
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
#if OPD_RUNTIME_039
    opdStallReport039();
#endif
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
        const uint32_t tcOk = &appsync_trust_stats ? __atomic_load_n(&appsync_trust_stats[0], __ATOMIC_RELAXED) : 0u;
        const uint32_t tcFail = &appsync_trust_stats ? __atomic_load_n(&appsync_trust_stats[1], __ATOMIC_RELAXED) : 0u;
        const uint32_t tcErr = &appsync_trust_stats ? __atomic_load_n(&appsync_trust_stats[3], __ATOMIC_RELAXED) : 0u;
        IOLog("cai-appsync: lib=%d/%d exec=%d/%d helper=%d/%d sb=%d/%d tc=%u/%u/%#x aes=%u fp=%u uid=%u unsup=%u last=%#x\n",
            appsync_mount_stages[0], appsync_mount_status[0],
            appsync_mount_stages[1], appsync_mount_status[1],
            appsync_mount_stages[2], appsync_mount_status[2],
            appsync_mount_stages[3], appsync_mount_status[3],
            tcOk, tcFail, tcErr,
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
