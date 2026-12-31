// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <kern/clock.h>
extern "C" {
void clean_dcache64(addr64_t, unsigned, int);
bool native_adreno_fences_detail(uint32_t *,uint32_t *,uint32_t *);
IOService *native_adreno_published_service(void);
extern volatile uint32_t native_ufs_dpu_state;
extern uint32_t opd2404_gpu_fence_wakeups[2];
extern uint32_t opd2404_manifest_diag[14], opd2404_scanout_waits[7], opd2404_dpu_proofs[3];
extern volatile uint32_t pad_smmu_large_stats[4], opd2404_smmu_observe_diag[15];
extern bool opd2404_dpu_ubwc_ready(void);
extern volatile uint32_t native_adreno_method_stats[22][4];
static uint32_t displayWaits;
void cai_display_demand();
extern "C" { uint32_t opd2404_flip_stats[5]; uint32_t opd2404_panel_mode[4] = {0, 60, 0, 0}; }
extern "C" { uint32_t opd2404_pack_workers[2]; }
extern "C" { uint32_t opd2404_source_views[4]; }
extern "C" { uint32_t opd2404_direct_latches; }
extern "C" { uint32_t opd2404_display_cadence[11]; }
extern "C" { unsigned opd2404_display_queue_events[3]; }
extern "C" { uint64_t opd2404_present_us[2]; }
extern "C" { uint32_t opd2404_dpu_interrupts[5]; }
extern "C" { uint32_t opd2404_vblank_stats[6]; }
static const uintptr_t *packedScanout;
static uintptr_t directScanout;
static unsigned packedPitch;
extern "C" { uint64_t opd2404_scanout_clean_bytes; }
extern "C" { uint32_t opd2404_scanout_clean_frames[3]; }
extern "C" { uint64_t opd2404_clean_frames[2], opd2404_clean_ns[2], opd2404_clean_worker_chunks, opd2404_clean_total_chunks, opd2404_clean_skipped_gpu, opd2404_clean_skipped_uncached, opd2404_direct_page_attr; }
extern "C" void opd2404_clean_scanout(uintptr_t address, unsigned bytes)
{
    // The four DPU pipes only read this validated BGRA surface. The GPU fence
    // has retired, and this retained view spans the entire pitched frame.
    clean_dcache64(address, bytes, false);
    __atomic_fetch_add(&opd2404_scanout_clean_bytes, bytes, __ATOMIC_RELAXED);
}
extern "C" void opd2404_scanout_latched(const uintptr_t *base, unsigned pitch, uintptr_t linear)
{
    packedScanout = base;
    packedPitch = pitch;
    directScanout = linear;
}
uint64_t opd2404_display_pacing[12];
int opd2404_timed_present_mode = 1;
int opd2404_relbuf_notify_mode = 1;
int opd2404_panel_active_hz = 120;
int opd2404_panel_auto_hz = 0;
uint32_t opd2404_panel_hz_switches = 0;
uint32_t opd2404_dpu_detach_stats[52];
int opd2404_dpu_ubwc_scanout = 2;
uint32_t opd2404_dpu_ubwc_flips = 0;
volatile int opd2404_dpu_gc_override = 0;
volatile int opd2404_dpu_wide_scanout = 1;
int opd2404_dpu_overlap_mode = 1;
int opd2404_dpu_shared_clean = 0;
int opd2404_dpu_skip_gpu_clean = 1;
int opd2404_dpu_reuse_layout = 1;
int opd2404_dpu_concurrent_wb = 1;
static uint32_t apiPowerRequests[3];
static bool logicalDisplayAsleep;
static uint32_t logicalDisplayWakeGen;
typedef int (*Opd2404GopPowerFn)(void *, unsigned long);
static Opd2404GopPowerFn gopPowerFn;
extern "C" bool opd2404_dp_set_sink_power(bool on) __attribute__((weak_import));
extern "C" IOReturn opd2404_wake_key_send(bool down) __attribute__((weak_import));

extern "C" void opd2404_register_gop_power_fn(Opd2404GopPowerFn fn)
{
    __atomic_store_n(&gopPowerFn, fn, __ATOMIC_RELEASE);
}

void opd2404_gop_set_asleep(bool asleep)
{
    __atomic_store_n(&logicalDisplayAsleep, asleep, __ATOMIC_RELEASE);
}

bool opd2404_gop_asleep()
{
    return __atomic_load_n(&logicalDisplayAsleep, __ATOMIC_ACQUIRE);
}

extern "C" uint32_t opd2404_gop_wake_gen()
{
    return __atomic_load_n(&logicalDisplayWakeGen, __ATOMIC_ACQUIRE);
}

extern "C" void opd2404_gop_bump_wake_gen()
{
    __atomic_fetch_add(&logicalDisplayWakeGen, 1u, __ATOMIC_RELEASE);
}

void opd2404_note_gop_power_request(unsigned long ordinal)
{
    __atomic_fetch_add(&apiPowerRequests[ordinal < 2 ? ordinal : 2], 1u, __ATOMIC_RELAXED);
}

static uint32_t padFenceQueries[4];
extern "C" int opd2404_frame_fences(uint32_t *issued, uint32_t *complete)
{

    if (native_adreno_published_service()) {
        uint32_t detail[3] = {};
        const bool valid = native_adreno_fences_detail(issued, complete, detail);
        if (detail[2] < 4) __atomic_add_fetch(&padFenceQueries[detail[2]], 1u, __ATOMIC_RELAXED);
        return valid ? 1 : 0;
    }

    return -1;
}

extern "C" void opd2404_display_fence_wait()
{

    __atomic_add_fetch(&displayWaits,1u,__ATOMIC_RELAXED); cai_display_demand();

}


// The macOS UFS trace sector is not reserved in the iPadOS Data layout.
void native_ufs_dpu_step(unsigned step,unsigned hz,unsigned frame,unsigned line,
                         unsigned pending,unsigned irq,unsigned fsr) {
    IOLog("cai-wb: step=%u hz=%u frame=%u line=%u pending=%u irq=%u fsr=%u\n",
          step,hz,frame,line,pending,irq,fsr);
}
void sheng_dpu_probe() {
    IOLog("cai-dpu: smmu=%u slots=20 mib=64\n",native_ufs_dpu_state);
}
void cai_dpu_health();
void cai_display_sample() {
    uint64_t ns=0;
    absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
    const auto read=[](const auto &x){return __atomic_load_n(&x,__ATOMIC_RELAXED);};
    IOLog("cai-dpu: us=%llu stage=%u smmu=%u hz=%u vb=%u latch=%u seq=%u run=%u best=%u irq=%u wait=%u direct=%u\n",
          (unsigned long long)(ns/1000),read(opd2404_flip_stats[0]),read(native_ufs_dpu_state),
          read(opd2404_panel_mode[1])==120 ? unsigned(read(opd2404_panel_active_hz)) : 60u,
          read(opd2404_vblank_stats[1]),read(opd2404_direct_latches),
          read(opd2404_display_cadence[2]),read(opd2404_display_cadence[0]),read(opd2404_display_cadence[1]),
          read(opd2404_gpu_fence_wakeups[1]),read(displayWaits),read(opd2404_dpu_detach_stats[51]));
    cai_dpu_health();
    const auto *d=opd2404_display_cadence;
    IOLog("cai-miss: before=%u after=%u both=%u query=%u fence=%u prepare=%u program=%u unknown=%u ubwc=%u\n",
          read(d[3]),read(d[4]),read(d[5]),read(d[6]),read(d[7]),read(d[8]),read(d[9]),read(d[10]),unsigned(opd2404_dpu_ubwc_ready()));
    IOLog("cai-pt: large=%u/%u contiguous=%u split=%u switch=%u submit=%u/%u/%u reject=%u/%u/%u\n",
          read(pad_smmu_large_stats[0]),read(pad_smmu_large_stats[1]),read(pad_smmu_large_stats[2]),
          read(pad_smmu_large_stats[3]),read(opd2404_smmu_observe_diag[0]),
          read(native_adreno_method_stats[5][0]),read(native_adreno_method_stats[19][0]),read(native_adreno_method_stats[21][0]),
          read(native_adreno_method_stats[5][1]),read(native_adreno_method_stats[19][1]),read(native_adreno_method_stats[21][1]));
    IOLog("cai-producer: jobs=%u no_manifest=%u complete=%u waits=%u wake=%u timeout=%u max_us=%u proof=%u/%u/%u map=%u\n",
          read(opd2404_manifest_diag[0]),read(opd2404_manifest_diag[1]),read(opd2404_manifest_diag[5]),
          read(opd2404_scanout_waits[0]),read(opd2404_scanout_waits[1]),read(opd2404_scanout_waits[2]),
          read(opd2404_scanout_waits[3]),read(opd2404_dpu_proofs[0]),read(opd2404_dpu_proofs[1]),
          read(opd2404_dpu_proofs[2]),read(opd2404_dpu_detach_stats[49]));
}
}
