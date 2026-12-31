void caiPanelIdentity(char (&text)[37]);
extern "C" unsigned opd2404_display_queue_events[3];
extern "C" void vc_progress_set(int enable, unsigned vc_delay);
extern "C" void opd2404_note_gop_power_on(void *);
extern "C" void opd2404_note_gop_power_request(unsigned long);
extern "C" void opd2404_gop_set_asleep(bool);
extern "C" bool opd2404_gop_asleep();
extern "C" void cai_touch_standby_changed();
extern "C" void cai_standby_changed();
// All transitions, including cold reset and rollback, run on the display gate.
// Publish the level before notifying waiters. Wake generation is independent:
// undoing a failed sleep need not pulse the shared panel reset.
static void caiSetDisplayAsleep(bool asleep) {
    const bool changed = opd2404_gop_asleep() != asleep;
    opd2404_gop_set_asleep(asleep);
    if (changed) {
        cai_touch_standby_changed();
        cai_standby_changed();
    }
}
extern "C" void opd2404_gop_bump_wake_gen();
typedef int (*Opd2404GopPowerFn)(void *, unsigned long);
extern "C" void opd2404_register_gop_power_fn(Opd2404GopPowerFn);
extern "C" int opd2404_panel_active_hz;
#define OPD2404_DIRECT_GOP 1
static constexpr unsigned kLegacyCurrentSwap=6720;
static constexpr unsigned kDisplayColorID=100,kDisplayTimingID=1000;
#include <stdint.h>
#include <kern/thread_call.h>
#include <libkern/c++/OSSerialize.h>
#define PAD_DPU_COMMIT_ACTIVE 1
#define PAD_BACKLIGHT_PM 1
extern "C" bool opd2404_backlight_power(bool);
extern "C" bool opd2404_backlight_power_restore(bool);
#define PAD_DPU_FENCE_GATE 1
extern "C" uint32_t opd2404_flip_stats[5], opd2404_pack_workers[2], opd2404_panel_mode[4];
extern "C" int opd2404_frame_fences(uint32_t *, uint32_t *);
extern "C" uint32_t opd2404_source_views[4];
extern "C" void opd2404_clean_scanout(uintptr_t, unsigned);
extern "C" int opd2404_dpu_shared_clean, opd2404_dpu_skip_gpu_clean;
extern "C" bool opd2404_consume_gpu_cleaned_import(uint64_t, size_t) __attribute__((weak_import));
extern "C" bool opd2404_pages_uncached(const uint64_t *, unsigned) __attribute__((weak_import));
extern "C" uint64_t opd2404_clean_frames[2], opd2404_clean_ns[2], opd2404_clean_worker_chunks, opd2404_clean_total_chunks, opd2404_clean_skipped_gpu, opd2404_clean_skipped_uncached, opd2404_direct_page_attr;
extern "C" uint32_t opd2404_scanout_clean_frames[3];
extern "C" uint32_t opd2404_direct_latches, opd2404_display_cadence[11];
extern "C" uint64_t opd2404_present_us[2];
extern "C" uint32_t opd2404_dpu_interrupts[5];
extern "C" uint32_t opd2404_dpu_detach_stats[52];
extern "C" int opd2404_dpu_ubwc_scanout;
extern "C" uint32_t opd2404_dpu_ubwc_flips;
extern "C" bool opd2404_query_ubwc_surface(uint64_t, uint32_t *, uint32_t *, uint32_t *, uint32_t *) __attribute__((weak_import));
class IOMemoryDescriptor;
extern "C" bool opd2404_retain_ubwc_companion(uint64_t, IOMemoryDescriptor **, uint32_t *, uint32_t *, uint32_t *, uint32_t *) __attribute__((weak_import));
extern "C" bool opd2404_ubwc_companion_matches(uint64_t, const IOMemoryDescriptor *, bool) __attribute__((weak_import));
extern "C" void opd2404_set_dpu_scanout_slot(unsigned, uint64_t) __attribute__((weak_import));
extern "C" void opd2404_display_fence_wait();
extern "C" void opd2404_scanout_latched(const uintptr_t *, unsigned, uintptr_t);
#define NATIVE_GPU_TRACE_OPTIONAL
#include "NativeGpuTrace.h"
#include "NativeLegacyRequest.h"
// SPDX-License-Identifier: BSD-2-Clause-Patent
// Reuse the unchanged original generic framebuffer implementation. Unknown
// backend leaves stop; this class is not yet a published system display.
#include "OriginalLegacyFramebufferABI.h"
#include "NativeGOPWire.h"
#include "NativeHalfCodes.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IODeviceMemory.h>
#include <kern/clock.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/pwr_mgt/IOPMpowerState.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>
#include <pexpert/pexpert.h>
#if defined(NATIVE_LEGACY_MACOS) && NATIVE_LEGACY_MACOS
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/OSKextLib.h>
#include <kern/thread.h>
#endif
extern "C" __attribute__((noreturn)) void native_legacy_backend_guard(unsigned,void *,void *);
extern "C" IOService *native_legacy_display_allocate(void);
extern "C" bool native_legacy_gop_mapping_observed(IOService *,IOMemoryMap *,uint32_t,uint32_t);
extern "C" void native_legacy_registration_observed(IOService *);
extern "C" void native_legacy_swap_stage(unsigned);
extern "C" void native_legacy_client_enter(task_t,uint32_t);
extern "C" void native_legacy_client_observed(IOReturn,IOUserClient *);
extern "C" void native_legacy_pm_observed(unsigned,IOReturn,unsigned long);
#if defined(NATIVE_LEGACY_MACOS) && NATIVE_LEGACY_MACOS
extern "C" void vc_progress_set(boolean_t enable,uint32_t vc_delay);   // osfmk/console/video_console.h
#endif
extern "C" IOMemoryDescriptor *native_legacy_surface_descriptor(OSObject *);
extern "C" uint64_t native_legacy_surface_width(OSObject *),native_legacy_surface_height(OSObject *);
extern "C" uint64_t native_legacy_surface_stride(OSObject *),native_legacy_surface_allocation(OSObject *);
extern "C" uint64_t native_legacy_surface_plane_stride(OSObject *, uint32_t);
extern "C" uint32_t native_legacy_surface_format(OSObject *),native_legacy_surface_planes(OSObject *);
extern "C" void native_legacy_frame_observed(unsigned kind,uint64_t count,uint64_t minx,uint64_t miny,uint64_t maxx,uint64_t maxy);
extern "C" void native_legacy_frame_colors_observed(const uint32_t *colors,const uint64_t *counts,uint64_t other);
extern "C" void native_legacy_swap_validation_observed(bool,unsigned,const void *,const void *);
// The surface of a rejected swap, as the validator read it: width, height, format, planes, stride, allocation, descriptor length.
extern "C" void native_legacy_surface_rejected(uint64_t,uint64_t,uint32_t,uint32_t,uint64_t,uint64_t,uint64_t);
extern "C" bool native_legacy_prepare_scanout(void);
extern "C" void native_legacy_transfer_observed(IOReturn,const void *,uint64_t);
extern "C" void native_legacy_copy_timing_observed(uint64_t ticks,uint64_t bytes);
extern "C" void native_legacy_retirement_observed(IOService *);
// GPU hand-off (boot-arg fb-gpu=1): the frame is offered to the privileged GPU client instead of being copied; the swap retires when the
// client reports the GPU copy done (native_legacy_gpu_complete). A refused offer or a failed copy uses the CPU copy below and is counted.
// format: NGP_BGRX8888, or for a half-float surface NGP_RGBA16F_LINEAR / NGP_RGBA16F_ENCODED (the client converts it on the GPU).
extern "C" bool native_legacy_gpu_offer(void *display,IOMemoryDescriptor *,uint64_t stride,uint32_t width,uint32_t height,uint32_t format);
// The compositor's swapped surfaces, for a display that fetches them itself: [0] distinct surfaces seen, [1] swaps checked; for the first four, at
// [2 + 3 * k]: allocation bytes, physical segments, largest segment (KiB). The pages are wired for the count and released.
extern "C" {volatile uint32_t native_legacy_surfaces[14];}
// Direct scanout (dpu-scanout=2): the display's two pipes fetch the compositor's surface through the display bank's window
// (NativeUfs native_ufs_dpu_map). [0] flips, [1] surfaces mapped, [2] map failures, [3] latches that took over 50 ms, [4] longest latch (us),
// [5] latch total (us, for the mean), [6] surfaces let go, [7] swaps that fell back to the copy, [8] flips back to the boot memory,
// [9] swaps held back until the GPU had written the frame (the compositor submits the swap when the command buffer is scheduled), [10] total
// and [11] longest wait (us), [12] waits that reached 250 ms, [13] waits of 8 ms or more (longer than a refresh at 120 Hz: the frame missed a flip).
extern "C" {volatile uint32_t native_legacy_direct[14];}
// Direct scanout v3 (40 u64, backward-compatible prefix [0..34] with v2):
// [0]=3; [19..25] active confirmed intervals in units of period; [26..30] 5 paths;
// [31] first confirmations; [32] rate changes; [33] invalid clock intervals;
// [34] unavailable validation times; [35] distinct_content_latches; [36] content_gen;
// [37] last_confirmed_latch_us; [38] duplicate_content_latches; [39] latch_ring_dropped.
static uint64_t native_legacy_phase1_obs[40];
static uint64_t phase1Sequence;
struct Phase1Write {
    Phase1Write(){__atomic_fetch_add(&phase1Sequence,1,__ATOMIC_ACQ_REL);}
    ~Phase1Write(){__atomic_fetch_add(&phase1Sequence,1,__ATOMIC_RELEASE);}
};
static void obsInc(unsigned slot,uint64_t n=1) {
    __atomic_fetch_add(&native_legacy_phase1_obs[slot],n,__ATOMIC_RELAXED);
}
static void obsSet(unsigned slot,uint64_t value) {
    __atomic_store_n(&native_legacy_phase1_obs[slot],value,__ATOMIC_RELAXED);
}
static uint64_t obsGet(unsigned slot) {
    return __atomic_load_n(&native_legacy_phase1_obs[slot],__ATOMIC_RELAXED);
}
extern "C" bool native_legacy_phase1_snapshot(uint64_t *out,unsigned count) {
    if(!out || (count!=36 && count!=40) || obsGet(0)!=3)return false;
    for(unsigned attempt=0;attempt<3;++attempt) {
        const auto seq=__atomic_load_n(&phase1Sequence,__ATOMIC_ACQUIRE);
        if(seq&1)continue;
        for(unsigned i=0;i<count;++i)out[i]=obsGet(i);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if(seq==__atomic_load_n(&phase1Sequence,__ATOMIC_RELAXED))return true;
    }
    return false;
}

struct Phase1DisplayHeader {
    char     magic[8];
    uint32_t version;
    uint32_t record_size;
    uint64_t total_written;
    uint32_t record_count;
    uint32_t dropped;
};
static_assert(sizeof(Phase1DisplayHeader) == 32, "P1DISP01 header must be 32B");

struct Phase1DisplayLatchRecord {
    uint64_t latch_confirm_us;
    uint64_t flip_submit_us;
    uint64_t validated_us;
    uint64_t content_hash64;
    uint32_t content_gen;
    uint32_t obs5_frame_id;
    uint32_t fence_wait_us;
    uint16_t vsync_hz;
    uint8_t  slot;
    uint8_t  flags;
};
static_assert(sizeof(Phase1DisplayLatchRecord) == 48, "P1DISP01 record must be 48B");

static constexpr uint32_t kPhase1LatchRingCap = 8192;
static IOLock *gPhase1LatchLock = nullptr;
static Phase1DisplayLatchRecord *gPhase1LatchRing = nullptr;
static uint64_t gPhase1LatchWritten = 0;

static inline uint16_t obs5Crc12(uint64_t top36) {
    uint16_t crc = 0;
    for (int bit = 35; bit >= 0; --bit) {
        const uint16_t msb = ((crc >> 11) ^ (uint16_t)((top36 >> bit) & 1u)) & 1u;
        crc = (uint16_t)((crc << 1) & 0xFFFu);
        if (msb) crc ^= 0x80Fu;
    }
    return crc;
}

// Decode 4-pixel BGRA8 high-nibble OBS5 stamp (16 bytes at x=0..3, y=128).
// Per pixel p=0..3: nibbles (3p+0, 3p+1, 3p+2) = (R>>4, G>>4, B>>4) = (b[4p+2]>>4, b[4p+1]>>4, b[4p+0]>>4).
static bool decodeObs5Stamp(const uint8_t px[16], uint32_t *outFrameId) {
    uint64_t val = 0;
    for (unsigned p = 0; p < 4; ++p) {
        const uint64_t r = (uint64_t)(px[4 * p + 2] >> 4);
        const uint64_t g = (uint64_t)(px[4 * p + 1] >> 4);
        const uint64_t b = (uint64_t)(px[4 * p + 0] >> 4);
        val = (val << 12) | (r << 8) | (g << 4) | b;
    }
    const uint64_t top36 = val >> 12;
    const uint16_t magic = (uint16_t)(top36 >> 24);
    const uint16_t crc = (uint16_t)(val & 0xFFFu);
    if (magic != 0xA5Cu || crc != obs5Crc12(top36)) return false;
    if (outFrameId) *outFrameId = (uint32_t)(top36 & 0xFFFFFFu);
    return true;
}

// Stratified 208 B pixel digest (4x4 grid + midline 8 pts + stamp 16 B) + optional OBS5 stamp decode.
static void sampleSurfaceDigest(IOMemoryDescriptor *memory, uint64_t stride, uint32_t width, uint32_t height,
                                uint64_t *outHash, uint32_t *outObs5FrameId, bool *outObs5Valid, bool *outReadErr) {
    *outHash = 0; *outObs5FrameId = 0; *outObs5Valid = false; *outReadErr = false;
    if (!memory || width < 4 || height < 4 || stride < (uint64_t)width * 4) { *outReadErr = true; return; }
    uint64_t hash = 14695981039346656037ULL;
    auto feed = [&](const uint8_t *buf, size_t n) {
        for (size_t i = 0; i < n; ++i) hash = (hash ^ buf[i]) * 1099511628211ULL;
    };
    uint8_t chunk[16] = {};
    const uint32_t maxX2 = width - 2;
    // 1. 4x4 grid (16 x 8 B = 128 B)
    for (uint32_t r = 0; r < 4; ++r) {
        const uint32_t y = ((2 * r + 1) * height) / 8;
        for (uint32_t c = 0; c < 4; ++c) {
            uint32_t x = ((2 * c + 1) * width) / 8;
            if (x > maxX2) x = maxX2;
            const uint64_t off = (uint64_t)y * stride + (uint64_t)x * 4;
            if (memory->readBytes(off, chunk, 8) != 8) { *outReadErr = true; return; }
            feed(chunk, 8);
        }
    }
    // 2. Midline y = h/2, 8 points (8 x 8 B = 64 B)
    const uint32_t midY = height / 2;
    for (uint32_t k = 0; k < 8; ++k) {
        uint32_t x = ((2 * k + 1) * width) / 16;
        if (x > maxX2) x = maxX2;
        const uint64_t off = (uint64_t)midY * stride + (uint64_t)x * 4;
        if (memory->readBytes(off, chunk, 8) != 8) { *outReadErr = true; return; }
        feed(chunk, 8);
    }
    // 3. Stamp pixels (x = 0..3, y = 128) (16 B)
    const uint32_t stampY = height > 128 ? 128 : (height - 1);
    const uint64_t stampOff = (uint64_t)stampY * stride;
    if (memory->readBytes(stampOff, chunk, 16) != 16) { *outReadErr = true; return; }
    feed(chunk, 16);
    *outHash = hash;
    uint32_t fid = 0;
    if (decodeObs5Stamp(chunk, &fid)) {
        *outObs5FrameId = fid;
        *outObs5Valid = true;
    }
}

extern "C" uint32_t native_legacy_phase1_latch_snapshot(void *out, uint32_t max_bytes) {
    if (!out || max_bytes < sizeof(Phase1DisplayHeader) || !gPhase1LatchLock || !gPhase1LatchRing) return 0;
    const uint32_t maxRecs = (max_bytes - (uint32_t)sizeof(Phase1DisplayHeader)) / (uint32_t)sizeof(Phase1DisplayLatchRecord);
    Phase1DisplayLatchRecord *dst = reinterpret_cast<Phase1DisplayLatchRecord *>(static_cast<uint8_t *>(out) + sizeof(Phase1DisplayHeader));
    IOLockLock(gPhase1LatchLock);
    const uint64_t written = gPhase1LatchWritten;
    const uint32_t avail = written < kPhase1LatchRingCap ? (uint32_t)written : kPhase1LatchRingCap;
    const uint32_t count = avail < maxRecs ? avail : maxRecs;
    const uint64_t dropped = written > kPhase1LatchRingCap ? written - kPhase1LatchRingCap : 0;
    const uint64_t startIdx = written - count;
    for (uint32_t i = 0; i < count; ++i) {
        dst[i] = gPhase1LatchRing[(startIdx + i) % kPhase1LatchRingCap];
    }
    IOLockUnlock(gPhase1LatchLock);
    Phase1DisplayHeader hdr = {};
    memcpy(hdr.magic, "P1DISP01", 8);
    hdr.version = 1;
    hdr.record_size = sizeof(Phase1DisplayLatchRecord);
    hdr.total_written = written;
    hdr.record_count = count;
    hdr.dropped = dropped > 0xffffffffull ? 0xffffffffu : (uint32_t)dropped;
    memcpy(out, &hdr, sizeof(hdr));
    return (uint32_t)(sizeof(hdr) + (size_t)count * sizeof(Phase1DisplayLatchRecord));
}
extern "C" bool native_adreno_fences(uint32_t *submitted,uint32_t *retired) __attribute__((weak_import));
extern "C" bool native_adreno_fences_detail(uint32_t *,uint32_t *,uint32_t *) __attribute__((weak_import));
// The swap lifecycle: native_legacy_ring holds the newest native_legacy_ring_cap events (allocated at start: a static array of this size no longer fits the kernel's data segment), {[0] microseconds since boot (64 bit), [1] event << 56 | slot + 1 << 48 |
// swaps validated and not retired << 40 | GPU fences outstanding << 24 | the request's tag (24 bits)}. Events: 1 swap validated, 2 fence wait
// begun, 3 fence passed, 4 flipped to a slot, 5 latched, 6 retired, 7 offered to the GPU copy, 8 blank frame. native_legacy_snap is the 64
// events before the first swap whose validation to flip took over 100 ms (native_legacy_snap_count 1 once taken). native_legacy_swapstat:
// [0] swaps validated, [1] kicks, [2] kicks refused for a swap in flight (transferred), [3] refused while the display is not ready, [4] with no
// validated head, [5] direct flips refused for a latch in flight, [6] fence waits begun, [7] swaps that took the copy path, [8] blank frames,
// [9] flips, [10] latches, [11] retires, [12] validation to flip over 100 ms, [13] the longest (us), [14] their total (us), [15] most swaps
// validated and not yet retired.
extern "C" {volatile uint64_t native_legacy_center_half[2];}
extern "C" {volatile uint64_t (*native_legacy_ring)[2]=nullptr;volatile uint32_t native_legacy_ring_cap=0;volatile uint32_t native_legacy_ring_count;volatile uint64_t native_legacy_snap[64][2];volatile uint32_t native_legacy_snap_count;volatile uint32_t native_legacy_swapstat[16];}
// What the compositor presents and where each frame goes: swaps accepted with [0] plain 'BGRA', [1] one-plane compressed '&BGA', [2] half-float
// 'RGhA'; [3] swaps refused for the surface's format and [4] that format (the last one); frames [5] the display pipes fetch themselves (8-bit
// only), handed to the GPU client as [6] 8-bit and [7] half float, converted by the CPU as [8] 8-bit and [9] half float. A render server
// that takes the device for a virtual machine draws half float (QuartzCore's IOMFBDisplay::framebuffer_pixel_format), which the display pipes
// cannot fetch: every such frame costs one more full-screen pass.
extern "C" {volatile uint32_t native_legacy_formats[10];}
static inline void countFormat(unsigned index) {native_legacy_formats[index]=native_legacy_formats[index]+1;}
extern "C" uint32_t native_ufs_dpu_map(unsigned slot,const uint64_t *pages,unsigned count) __attribute__((weak_import));
extern "C" volatile uint32_t native_ufs_dpu_state __attribute__((weak_import));
static void noteSurface(OSObject *surface,IOMemoryDescriptor *memory)
{
    static OSObject *seen[4];
    native_legacy_surfaces[1]=native_legacy_surfaces[1]+1;
    for(OSObject *known:seen)if(known==surface)return;
    const unsigned k=native_legacy_surfaces[0];
    native_legacy_surfaces[0]=k+1;
    if(k>=4)return;
    seen[k]=surface;
    if(memory->prepare()!=kIOReturnSuccess)return;
    uint32_t segments=0;uint64_t largest=0;
    for(IOByteCount offset=0,length=0;offset<memory->getLength() && segments<100000;offset+=length,++segments) {
        if(!memory->getPhysicalSegment(offset,&length,kIOMemoryMapperNone) || !length)break;
        if(length>largest)largest=length;
    }
    memory->complete();
    native_legacy_surfaces[2+3*k]=uint32_t(memory->getLength());native_legacy_surfaces[3+3*k]=segments;native_legacy_surfaces[4+3*k]=uint32_t(largest>>10);
}
extern "C" void native_legacy_gpu_fallback_observed(int status);
// Swaps retired when the GPU client took the frame (before its copy finished), and copies that then failed after such a retirement.
extern "C" {volatile uint64_t native_legacy_early_retires,native_legacy_early_failures;}
// Swaps the family gave up on after waiting 5 s for them (cancelSwapsAfterTimeout).
extern "C" {volatile uint64_t native_legacy_swap_timeouts;}
// Display refresh tick (boot-arg vsync=<Hz>, 0 or absent: off). The original family sends the compositor's vsync message (type 5)
// through native_legacy_vsync_notify, the unchanged original sender, but only a platform subclass calls it from the panel's vblank and
// that subclass is not part of this port: without it the render server never saw a vsync. The GOP scanout has no vblank interrupt, so a
// work-loop timer stands in for it while at least one client has vsync notifications enabled. Events: 0 armed, 1 sent, 2 idle (no client),
// 3 late (deadline passed, cadence restarted), 4 started, 5 refresh properties reported at that rate.
extern "C" void native_legacy_vsync_notify(void *display,uint64_t timestamp,uint64_t continuousTime,uint64_t interval);
// The panel's refresh rate in Hz for the tick and the refresh properties below (0: none, the render server's own 1/60 s). By default
// boot-arg vsync; a platform may answer otherwise (its display device's mode).
extern "C" __attribute__((weak)) unsigned native_legacy_refresh_hz(void) {
    unsigned requested=0; if (PE_get_default("opd2404-panel-120hz",&requested,sizeof(requested)) && requested==1) return __atomic_load_n(&opd2404_panel_mode[1], __ATOMIC_ACQUIRE)==120u ? unsigned(__atomic_load_n(&opd2404_panel_active_hz,__ATOMIC_ACQUIRE)) : 60u;
    unsigned hz=0;PE_parse_boot_argn("vsync",&hz,sizeof(hz));return hz;
}
// The unchanged original setDisplayRefreshProperties: publishes IOMFBDisplayRefresh from slot 301 (getRefreshAttributes below).
extern "C" bool native_legacy_set_refresh_properties(void *display);
extern "C" bool caiSerializeJobPhases(void *, void *, OSSerialize *);
extern "C" bool caiSerializeBlockCycles(void *, void *, OSSerialize *);
extern "C" void native_legacy_vsync_observed(unsigned event,unsigned hz);
extern "C" uint64_t mach_continuous_time(void);
extern "C" void flush_dcache64(addr64_t addr,unsigned count,int phys);
// The SM8650 display accepts BGRA and single-plane &BGA. Only a verified
// producer registration permits interpreting the backing as UBWC.
static inline bool nativeBgra(uint32_t format,uint32_t planes) {
    return (format==0x42475241 && !planes) || (format==0x26424741 && planes<=1);
}
extern "C" volatile int opd2404_dpu_wide_scanout __attribute__((weak_import));
static inline bool nativeDirectRgb(uint32_t format,uint32_t planes) {
    if (nativeBgra(format,planes)) return true;
    return !planes && (format==0x6c313072u || format==0x52476841u) &&
           (!&opd2404_dpu_wide_scanout || __atomic_load_n(&opd2404_dpu_wide_scanout,__ATOMIC_RELAXED)!=0);
}
// The native display reads the actual stride from each IOSurface. Additional
// checks for a half-float linear attachment apply to every import path.
extern "C" uint32_t caiCreateStats[29];
static uint32_t caiPipeStats[9] = {};
static inline void caiPipeCount(unsigned slot) {
    __atomic_fetch_add(&caiPipeStats[slot],1u,__ATOMIC_RELAXED);
}
static inline bool caiHalfFits(uint32_t format,uint32_t w,uint32_t h,
                               uint64_t row,uint64_t bytes,uint64_t length) {
    if (format!=0x52476841u) return true;
    if (!w || !h || row<uint64_t(w)*8 || row>65535 || (row&3u) ||
        bytes<row*h || length<bytes) {
        caiPipeCount(0);
        return false;
    }
    return true;
}
static inline void caiImported(uint32_t format,uint64_t pitch) {
    if (format==0x52476841u) {
        if (pitch==24000) caiPipeCount(1);
        if (pitch==24064) caiPipeCount(2);
    }
}
static inline void caiProgrammed(uint32_t format,unsigned pitch,bool vig,unsigned index) {
    if (format!=0x52476841u) return;
    if (pitch==24000) caiPipeCount(3);
    if (pitch==24064) {
        if (vig && index<4) caiPipeCount(4+index);
        else caiPipeCount(8);
    }
}
static __attribute__((minsize)) bool caiSerializeAllocation(void *,void *,OSSerialize *serializer) {
    static const char *const labels[] = {"RootCalls","TransportSkip","Decoded","SizeMatch",
        "FormatMatch","BackingSkip","NameSkip","Marked","Prealigned","SizeSkip","Edited",
        "EncodeError","Created","CreateError",
        "RegionTag","RegionUnknown","External","Pool","PlaneList","PlaneCount","Offset",
        "Nonlinear","TypedName","Marker","RowMissing","RowTight","RowOther","SizePresent","RegionFrame",
        "InvalidBounds","ImportTight","ImportPadded",
        "WriteTight","Vig0","Vig1","Vig2","Vig3","Dma"};
    static_assert(sizeof(labels)/sizeof(*labels)==38);
    auto *sample=OSDictionary::withCapacity(38);
    if(!sample)return false;
    bool ok=true;
    for(unsigned i=0;i<38 && ok;i++) {
        uint32_t n=i<29?__atomic_load_n(&caiCreateStats[i],__ATOMIC_RELAXED):
                         __atomic_load_n(&caiPipeStats[i-29],__ATOMIC_RELAXED);
        OSNumber *value=OSNumber::withNumber(n,32);
        ok=value && sample->setObject(labels[i],value);
        if(value)value->release();
    }
    ok=ok && sample->serialize(serializer);
    sample->release();
    return ok;
}

extern "C" uint32_t cai_panel_turn;
// Producer and display share an aligned layout word past the physical
// image, in storage requested explicitly by this board's CA allocator.
// No pixel, row padding, address, index or fence is encoded in the tag.
namespace cai_panel {
constexpr uint64_t bytes=24064ULL*2120;
constexpr uint64_t bytesBgra=12032ULL*2120;
static inline uint64_t bytesFor(uint64_t pitch) {
    return pitch==24064 ? bytes : (pitch==12032 ? bytesBgra : 0ULL);
}
static inline uint64_t spanFor(uint64_t pitch) {
    const uint64_t b=bytesFor(pitch);
    return b ? (b+128) : 0ULL;
}
static inline bool isPanelFormat(uint32_t fmt, uint64_t pitch) {
    return (fmt==0x52476841u && pitch==24064u) || (fmt==0x42475241u && pitch==12032u);
}
// A different high word denotes an explicitly imported linear panel.
constexpr uint64_t direct=0x4341445200000001ULL;
constexpr uint64_t prefix=0x4350485400000000ULL;
static inline uint64_t *word(void *base,uint64_t available,uint64_t pitch) {
    const uint64_t b=bytesFor(pitch);
    if(!base || (uintptr_t(base)&7u) || !b || available!=b+128) return nullptr;
    return reinterpret_cast<uint64_t *>(static_cast<uint8_t *>(base)+b);
}
static inline uint64_t token(uint32_t n) { return prefix|uint64_t(n?n:1u); }
// Distinguish panels stored in the common scan mount from legacy portrait.
static inline uint64_t fixedToken(uint32_t n) {
    return 0x43504d5400000000ULL | uint64_t(n?n:1u);
}
static inline bool mounted(uint64_t tag) {return tag==fixedToken(uint32_t(tag));}
static inline bool turned(uint64_t value) {
    return value==token(uint32_t(value)) || mounted(value);
}
static inline uint64_t read(const uint64_t *p) {
    return p ? __atomic_load_n(p,__ATOMIC_ACQUIRE) : 0;
}
}
// The first word of the board's 128-byte trailer describes scan layout.
// A second aligned word only protects CPU writeback after a real GPU submit.
// It cannot signal a GPU fence. Never encode an address or a handle here.
namespace cai_panel {
constexpr uint64_t copying = 0x4341574200000001ULL;
constexpr uint64_t failed  = 0x4341574200000002ULL;
[[maybe_unused]] static inline unsigned gate(const uint64_t *layout) {
    const auto t=read(layout ? layout+1 : nullptr);
    return t==copying ? 1u : t==failed ? 2u : 0u;
}
[[maybe_unused]] static inline bool start(uint64_t *layout) {
    if(!layout || !mounted(read(layout)) || read(layout+1))return false;
    // The caller already holds the unique write reservation on this root.
    __atomic_store_n(layout+1,copying,__ATOMIC_RELEASE);
    return true;
}
[[maybe_unused]] static inline bool finish(uint64_t *layout,uint64_t previous,bool ok) {
    if(!layout || read(layout+1)!=copying)return false;
    const auto now=read(layout);
    const bool complete=ok && mounted(now) && now!=previous;
    __atomic_store_n(layout+1,complete?0ULL:failed,__ATOMIC_RELEASE);
    return complete;
}
// The root is still reserved. Only a fresh, successful full synchronous
// writeback may repair a failed slot. Never release another writer's gate.
[[maybe_unused]] static inline bool recover(uint64_t *layout,uint64_t previous,bool complete) {
    if (!complete || !layout) return false;
    const auto now=read(layout);
    if (!mounted(now) || now==previous) return false;
    uint64_t expected=failed;
    return __atomic_compare_exchange_n(layout+1,&expected,0ULL,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}
}
static inline uint64_t padSurfaceStride(OSObject *surface) {
    if (!surface) return 0;
    return native_legacy_surface_stride(surface);
}
// 64-bit RGBA half float ('RGhA', one plane): iPadOS 27's render server picks it for this panel's framebuffer once a Metal device renders
// (every Metal frame was refused while only BGRA was taken). The copy converts it to the scanout's BGRA (convertHalfRows below).
static inline bool nativeHalf(uint32_t format,uint32_t planes) {return format==0x52476841 && !planes;}
static inline bool nativeScanoutFormat(uint32_t format,uint32_t planes) {return nativeBgra(format,planes) || nativeHalf(format,planes) || (format==0x6c313072u && !planes);}
// One byte per positive half bit pattern (32768); negative values and NaNs give 0, values of 1.0 and above 255.
static uint8_t *halfTable() {
    static uint8_t *table;
    if(table)return table;
    uint8_t *made=static_cast<uint8_t *>(IOMalloc(32768));
    if(!made)return nullptr;
    unsigned mode=1;PE_parse_boot_argn("fb-half",&mode,sizeof(mode));
    const uint16_t *thresholds=mode==2?native_half::kEncoded:native_half::kLinear;
    unsigned code=0;
    for(unsigned bits=0;bits<32768;++bits) {
        while(code<255 && bits>=thresholds[code])++code;
        made[bits]=(bits>=0x7c00)?(bits==0x7c00?255:0):uint8_t(code);
    }
    if(!__sync_bool_compare_and_swap(&table,(uint8_t *)nullptr,made))IOFree(made,32768);
    return table;
}
// Rows of RGBA half floats to the scanout's BGRA rows (alpha opaque). Returns false when the table cannot be made or a row runs past either end.
static bool convertHalfRows(volatile void *dst,uint64_t dstLength,uint64_t dstStride,const void *src,uint64_t srcLength,uint64_t srcStride,
                            uint32_t width,uint32_t height) {
    const uint8_t *table=halfTable();
    if(!table || dstStride<uint64_t(width)*4 || srcStride<uint64_t(width)*8 || !height ||
       dstStride*(height-1)+uint64_t(width)*4>dstLength || srcStride*(height-1)+uint64_t(width)*8>srcLength)return false;
    for(uint32_t y=0;y<height;++y) {
        const uint64_t *in=reinterpret_cast<const uint64_t *>(static_cast<const uint8_t *>(src)+srcStride*y);
        volatile uint32_t *out=reinterpret_cast<volatile uint32_t *>(static_cast<volatile uint8_t *>(dst)+dstStride*y);
        for(uint32_t x=0;x<width;++x) {
            const uint64_t p=in[x];
            const uint32_t r=uint32_t(p)&0xffff,g=uint32_t(p>>16)&0xffff,b=uint32_t(p>>32)&0xffff;
            const uint32_t rv=(r&0x8000)?0:table[r],gv=(g&0x8000)?0:table[g],bv=(b&0x8000)?0:table[b];
            out[x]=0xff000000u|(rv<<16)|(gv<<8)|bv;
        }
    }
    return true;
}
#if defined(NATIVE_LEGACY_MACOS) && NATIVE_LEGACY_MACOS
// macOS: the family's swap-info sender (swap_info_notify_dispatch_gated, bound by the build) and this kernel's own async result
// sender (protected in IOUserClient.h).
extern "C" void native_legacy_swap_info_dispatch(void *display,void *blob);
IOReturn nativeSendAsyncResult(io_user_reference_t *reference,IOReturn result,io_user_reference_t *args,UInt32 count,IOOptionBits options)
    __asm("__ZN12IOUserClient28sendAsyncResult64WithOptionsEPyiS0_jj");
// macOS reads the display's modes from its timing and color elements (CoreDisplay, WindowServer): IOAVFamily's constructors, bound
// by the build (IOAVVideoTimingElement::withData, ::setColorElements, IOAVVideoColorElement::withCapabilities). The enumerations
// are passed as their integer values.
extern "C" OSObject *native_legacy_ioav_timing(const void *data,uint32_t standardType,uint32_t timingStandard);
extern "C" void native_legacy_ioav_timing_colors(OSObject *timing,OSArray *colors);
// IOMobileFramebufferLegacy::hotPlug_notify(unsigned long long) (macOS): the digital out state IOMobileFramebufferGetDigitalOutState answers.
extern "C" void native_legacy_hotplug_notify(void *display,uint64_t state);
// The request fields validateSwap reads (rectangles, layer masks, options, dimensions, surfaces), for the rejection report of the board probe.
extern "C" const unsigned native_legacy_request_layout[6]={kRequestRect0,kRequestRect1,kRequestMasks,kRequestOptions,kRequestDims,kRequestSurfaces};
extern "C" OSObject *native_legacy_ioav_color(uint32_t standardType,uint32_t depth,uint32_t encoding,uint32_t range,uint32_t eotf,
    uint32_t colorimetry,bool,const OSDictionary *,const OSDictionary *,const OSDictionary *,const OSSet *);
// IOAVElement: its ID (u64) and score (u32); the byte after the score marks an invalid score (IOAVElement::init clears the ID,
// copyProperties reads all three, hasValidScore tests the byte, 26C5035r).
static constexpr unsigned kIOAVElementID=16,kIOAVElementScore=24;
static constexpr uint64_t kDisplayColorID=100,kDisplayTimingID=1000;
#endif
extern "C" IOReturn caiFramebufferBrightness(OSNumber *);
class NativeLegacyDisplay;
static NativeLegacyDisplay *gDirectDisplay=nullptr;
extern "C" void native_legacy_direct_snapshot(void);
// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOLocks.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include "PadDpuPanelData.h"
#include "PadDpuPlanes.h"
#include "PadDpuRm.h"
#include "PadDpuSurface.h"
#include "PadDpuUbwc.h"
#include "PadDpuColor.h"
#include "PadDpuLutDma.h"
#include "PadDpuWriteback.h"
#include "PadDpuDsc.h"
#include "PadDpuBringup.h"
#include "PadDpuPower.h"
static struct { uint32_t qualified, computedMatch, synthesized, restored, sent, errors; } padDscDiag;
extern "C" void native_ufs_dpu_smmu_info(uint32_t [6]) __attribute__((weak_import));
extern "C" bool native_ufs_dpu_smmu_rearm(void) __attribute__((weak_import));
static struct { uint32_t decoder, boot[3], configured, rejected, ready; } padUbwcDiag;
extern "C" bool opd2404_dpu_ubwc_ready(void) {
    return __atomic_load_n(&padUbwcDiag.ready,__ATOMIC_ACQUIRE)!=0;
}
extern "C" uint32_t native_ufs_dpu_writeback(IOBufferMemoryDescriptor *) __attribute__((weak_import));
extern "C" void native_ufs_dpu_step(unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned)
    __attribute__((weak_import));
// A synchronous request owns the wired target across command-gate entries.
// Neither CPU pass runs while a DMA engine still owns the buffer.
struct PadWbTarget {
    uint16_t *pixels;
    unsigned w, h;
    enum Phase { Begin, Prime, Read, Done } phase=Begin;
    uint8_t *data=nullptr;
    pad_dpu::wb::Frame frame{};
    void prepare() {
        pad_dpu::wb::seed(data);
        flush_dcache64(reinterpret_cast<uintptr_t>(data),pad_dpu::wb::bytes,false);
    }
    void readback(bool whole) {
        flush_dcache64(reinterpret_cast<uintptr_t>(data),pad_dpu::wb::bytes,false);
        frame=pad_dpu::wb::readFrame(data,whole,pixels,w,h);
    }
};
enum PadPanelOp : unsigned {
    PadSetRefresh=0, PadSetCabc, PadCapture, PadEndCapture, PadColdReset,
    PadSetHsic, PadSetDither, PadSetIgc, PadSetGamut, PadReleaseDma45, PadSetDim,
};
extern "C" int opd2404_dpu_concurrent_wb __attribute__((weak_import));
extern "C" volatile int opd2404_dpu_gc_override __attribute__((weak_import));
extern "C" volatile int opd2404_dpu_wide_scanout __attribute__((weak_import));
static struct {
    uint64_t elapsed, yielded;
    uint32_t captures, overlaps, latches, longestHeld;
} padWbTime;
static struct {
    uint32_t started, complete, failed, drainFailed, tap, irq, pending, fsr, lines[2], coverage, checksum;
    uint32_t dbg[8];
    uint64_t full[2];
} padWbDiag;
static struct {
    uint32_t gamma, middle, end, matrices, loc, func, flushed, failed, timeout, denied;
    uint32_t offsets, hsic, dither, igc, gamut, colorId, lutOk, lutFail, lutLastSt;
    int64_t last[15];
} padColorDiag;
extern "C" uint64_t pad_surface_plane_offset(OSObject *, uint32_t);
extern "C" uint64_t pad_surface_plane_size(OSObject *, uint32_t);
extern "C" uint64_t pad_surface_plane_width(OSObject *, uint32_t);
extern "C" uint64_t pad_surface_plane_height(OSObject *, uint32_t);
extern "C" uint64_t pad_surface_plane_element(OSObject *, uint32_t);
// IOSurface::copy_value always writes the seed, even if the key is absent.
extern "C" OSObject *pad_surface_copy_value(OSObject *, const char *, uint32_t *)
    __attribute__((nonnull(1, 2, 3)));
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOCommandGate.h>
extern "C" IOReturn armcpu_spi_attach(uint32_t, bool, void (*)(void *), void *, uint32_t *, uint64_t *);
extern "C" IOReturn armcpu_spi_mask(uint32_t, bool);
extern "C" uint32_t opd2404_vblank_stats[6];
extern "C" { uint32_t opd2404_gpu_fence_wakeups[2]; }
extern "C" { uint32_t opd2404_gpu_fence_snapshots; }
extern "C" { uint64_t opd2404_fence_dispatch[3]; }
extern "C" { uint32_t opd2404_fence_gate[2]; }
extern "C" { uint64_t opd2404_swap_queue[5]; }
extern "C" { uint64_t opd2404_swap_history_skipped; }
extern "C" { uint64_t opd2404_committed_swaps[3]; }
extern "C" int opd2404_panel_active_hz;
extern "C" int opd2404_panel_auto_hz;
extern "C" uint32_t opd2404_panel_hz_switches;
extern "C" uint32_t native_ufs_dpu_live(unsigned) __attribute__((weak_import));
extern "C" int opd2404_panel_set_hz(int hz);
extern "C" volatile uint32_t native_legacy_swapstat[16];
extern "C" volatile uint32_t native_legacy_direct[14];
extern "C" unsigned opd2404_display_queue_events[3];
extern "C" uint32_t opd2404_flip_stats[5];
extern "C" int opd2404_dpu_ubwc_scanout;
extern "C" uint32_t opd2404_dpu_ubwc_flips;
extern "C" int opd2404_dpu_reuse_layout __attribute__((weak_import));
struct PadProgramTotals { uint64_t calls, writes, ticks; };
static PadProgramTotals padPrograms[3][2];
extern "C" bool opd2404_surface_fences(const PadDpuSurface *, unsigned, uint32_t *, uint32_t *,
                                       uint32_t *) __attribute__((weak_import));
static struct {
    uint32_t precise, skipped, global, scaledUbwc, rejects, retries, rescued, stuck;
    uint32_t video8, video10, fmt10, fmtFp16, fmtHdr, layers[5], noRoute, csc, scaled;
    uint32_t noSurface, noPlan, newSlot, descriptor, companion, empty;
    uint32_t refused[11], lastAliases, pendingGlobal, pendingExact, noSnapshot, unrelated;
    uint32_t scaledFormat, scaledWidth, scaledHeight, scaledPitch;
    uint32_t ubwcSamples, ubwcDataErrors, ubwcMetaErrors, ubwcLastData, ubwcLastMeta, ubwcErrorPipes;
    uint32_t deferred, idleWake, resolvedWake, shortWake, globalWake, resolvedTimer;
    uint32_t rmBorrows, rmDma45, rmMultiRect, rmReleases, flipFlips, bgArgb, dimArgb;
} padDpuPerf;
extern "C" uint32_t opd2404_manifest_diag[14] __attribute__((weak_import));
extern "C" uint32_t opd2404_dpu_proofs[3] __attribute__((weak_import));
static uint64_t padMappingSerial;

static inline void padDpuCount(uint32_t &n) {
    __atomic_fetch_add(&n, 1u, __ATOMIC_RELAXED);
}

// Cache the swap-history boot option for the display and health-report threads.
// A failed history-ring allocation must not disable the other requested probes.
static bool padSwapProbes;
static inline bool padSwapProbesEnabled() {
    return __atomic_load_n(&padSwapProbes, __ATOMIC_RELAXED);
}

// The display gate publishes the physical key of each scaled or UBWC-companion
// RGB buffer before querying producers until both interfaces latch its
// replacement. Producers check the imported buffer, including a separate
// compressed allocation.
extern "C" void opd2404_scanout_released(void) __attribute__((weak_import));
extern "C" uint32_t opd2404_scanout_waits[7] __attribute__((weak_import));
extern "C" uint32_t opd2404_alias_writes[2] __attribute__((weak_import));
// Copy page-table identities only. The GPU scheduler must never call back
// into the display workloop or take its gate while resolving a write.
static PadDpuSurface padScanKeys[8];
static uint32_t padScanMask;
extern "C" unsigned opd2404_scanout_keys(PadDpuSurface *out) {
    uint32_t mask=__atomic_load_n(&padScanMask,__ATOMIC_ACQUIRE);
    unsigned count=0;
    while (mask) {
        const unsigned i=__builtin_ctz(mask);
        mask&=mask-1;
        const auto &slot=padScanKeys[i];
        const auto serial=__atomic_load_n(&slot.mapping,__ATOMIC_ACQUIRE);
        if (!serial) continue;
        PadDpuSurface s{__atomic_load_n(&slot.first,__ATOMIC_RELAXED),
            __atomic_load_n(&slot.middle,__ATOMIC_RELAXED),__atomic_load_n(&slot.last,__ATOMIC_RELAXED),
            __atomic_load_n(&slot.iova,__ATOMIC_RELAXED),__atomic_load_n(&slot.pages,__ATOMIC_RELAXED),serial};
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&slot.mapping,__ATOMIC_RELAXED)==serial) out[count++]=s;
    }
    return count;
}
static struct {
    uint64_t shown[4], next[4], preparing[4], anchors[4];
    uint32_t armed, repeated, writes, onScreen, beforeLatch, onAnchor, unknown;
    uint32_t linear, reserved, canceled;
} padPlaneUse;
extern "C" bool opd2404_scanout_busy(uint64_t first) {
    if (!first) return false;
    for (unsigned i=0; i<4; ++i) {
        // Each handoff publishes the successor before clearing its predecessor.
        if (__atomic_load_n(padPlaneUse.preparing+i,__ATOMIC_ACQUIRE)==first ||
            __atomic_load_n(padPlaneUse.next+i,__ATOMIC_ACQUIRE)==first ||
            __atomic_load_n(padPlaneUse.shown+i,__ATOMIC_ACQUIRE)==first) return true;
    }
    return false;
}
extern "C" void opd2404_dpu_note_write(uint64_t first) {
    if (!first) { padDpuCount(padPlaneUse.unknown); return; }
    padDpuCount(padPlaneUse.writes);
    for (unsigned i=0;i<4;++i) {
        if (__atomic_load_n(padPlaneUse.shown+i,__ATOMIC_ACQUIRE)==first)
            padDpuCount(padPlaneUse.onScreen);
        if (__atomic_load_n(padPlaneUse.next+i,__ATOMIC_ACQUIRE)==first)
            padDpuCount(padPlaneUse.beforeLatch);
        if (__atomic_load_n(padPlaneUse.anchors+i,__ATOMIC_ACQUIRE)==first)
            padDpuCount(padPlaneUse.onAnchor);
    }
}

static struct {
    uint32_t failure, failedRate, esdCfg[2], esdIo[2], resetCfg;
    uint32_t measuredMilliHz[2], ack[2], intStatus[2], failedPacket;
    uint32_t txErrors, txPackets, rollback, rollbackFailures;
    uint32_t standby, resume, reinit, esd, esdFlags, esdFailures;
    uint32_t modeWaits, modeTimeouts;
} padPanelDiag;

static struct {
    bool valid;
    uint32_t vig[4][12]; // 00,08,0c,10,14,24,30,34,38,100,104,108
    uint32_t lm[4][8];   // 00,04,08,10,68,6c,80,84
    uint32_t ctl[24];    // 00..0c,14,18,40..4c,70..7c,a0..ac,b8..c4,e4,e8,f4,fc
    uint32_t pixels[8];  // live shown L0 pixel samples
    uint32_t pixMeta[4]; // w, h, stride, len
    uint32_t bootUnderrun[2];
    uint32_t clearCount;
    uint32_t staleTransRescued;
    uint32_t retireFailCount;
    uint32_t unvalReqCount;
    uint32_t unvalMeta[4]; // updated, disabled, bg, layers
    uint32_t liveSnap[16]; // trans,pend,act,famCur,famPend,pendVal,fence,fMs,timed,flReg,flMask,valCnt,lastExit,actBits,fTarget,fRet
    uint32_t clearSnap[16];
} padDpuDiag;

#if PAD_DPU_COMMIT_ACTIVE
extern "C" int opd2404_dpu_overlap_mode;
extern "C" uint64_t cai_ls_boot_stats[16];
extern "C" uint64_t cai_sensor_metric(unsigned);
extern "C" uint64_t cai_hid_metric(unsigned);
extern "C" uint64_t cai_audio_metric(unsigned);
extern "C" uint64_t cai_clock_metric(unsigned);
extern "C" uint64_t cai_poster_metric(unsigned);

static unsigned caiFrameInfoSeen;
static bool padOverlapEnabled() {
    return __atomic_load_n(&opd2404_dpu_overlap_mode, __ATOMIC_RELAXED) != 0;
}

// OPD2404 iPadOS. All times are in Mach absolute ticks. The panel measurement
// comes from the reference 64-edge estimator, never from userspace cadence.
namespace cai_timing {
static inline bool highRefresh(unsigned hz) {
    return hz == 120u || hz == 144u;
}
static inline uint64_t period(uint64_t nominal, uint64_t measured) {
    const auto tolerance=nominal/64u;
    return nominal && measured && measured>=nominal-tolerance &&
        measured<=nominal+tolerance ? measured : nominal;
}
static inline bool current(uint64_t now, uint64_t edge, uint64_t p) {
    return p && edge && edge<=now && now-edge<p;
}
static inline bool fresh(uint64_t ts,uint64_t last,uint64_t p) {
    return p && ts>last && (!last || ts-last>=p*3/4);
}
static inline bool paired(uint64_t now,uint64_t edge,uint64_t p,uint64_t start,
                          uint64_t previous,uint32_t left,uint32_t right) {
    return start && edge>start && edge>previous && current(now,edge,p)
        && left==1u && right==1u;
}
static inline bool reached(uint32_t target,uint32_t issued,uint32_t retired) {
    return int32_t(issued-target)>=0 && int32_t(retired-target)>=0 && int32_t(issued-retired)>=0;
}
static inline uint64_t watchdog(uint64_t now,uint64_t hw,uint64_t prev,uint64_t p) {
    // A software tick can only stand in for a missing edge. Keep its deadline
    // tied to the last hardware edge, including when a callback ran late.
    if (hw && now>=hw && now-hw<2*p) return hw+2*p;
    if (prev && prev<=now && now-prev<p) return prev+p;
    return now+p;
}
enum Index { Recheck, Found, Interrupt, Edge, Stamp, Software, Hardware,
             Late, Wake, WaitNs, ReadyNs, ProgramNs, AfterNs, Samples, QueryNs, Phases,
             ValidationSamples, ToValidationNs, FromValidationNs, QueryMissSamples,
             MissToValidationNs, MissFromValidationNs, MissValidationLate, MissQueryLate,
             PhaseArm, PhaseFine, PhaseIrq, PhaseFirst, PhasePoll, PhaseAdjust,
             TouchPairs, TouchGaps, TouchPre, TouchWait, Client0, Client5,
             StagedAtLatch, StagedOnly, ValidatedBeforeLatch, FirstChecks, FirstCheckNs,
             FirstBusy, FirstPending, FenceRetries, FenceBackoff, FenceNearEdge, Count };
static uint64_t totals[Count];
static inline void note(unsigned key,uint64_t amount=1) {
    __atomic_fetch_add(&totals[key],amount,__ATOMIC_RELAXED);
}
static inline void elapsed(unsigned key,uint64_t start,uint64_t end) {
    if (start && end>start) {
        uint64_t ns=0;
        absolutetime_to_nanoseconds(end-start,&ns);
        note(key,ns);
    }
}
// Chiron525, 15 Ultra display driver, armFlipPollTimer / vsyncTick.
// Predict deadlines only. Never publish estimates as presentation timestamps.
struct LatchClock {
    uint64_t base=0, period=0, pending=0;
    bool first=false, contact=false;
    // Resolve the modulo ambiguity around a boundary with the two actual
    // pre-program frame counters. A late submission cannot add a whole cycle.
    uint64_t predict(uint64_t now,uint64_t p,uint32_t left,uint32_t right) const {
        if (!base || !p || period!=p || now<base || now-base>16*p ||
            left!=right || left>=16) return 0;
        const uint64_t edge=base+(left+1ull)*p;
        return edge>now && edge-now<p ? edge : 0;
    }
    static uint64_t correct(uint64_t next,uint64_t latch,uint64_t p) {
        if (!p || !latch || next<latch) return next;
        const uint64_t err=(next-latch)%p;
        return err>p/2 ? next+(p-err)/4 : next-err/4;
    }
    void observe(uint64_t latch,uint64_t p,bool precise) {
        // A coarse timer may have been serviced late. Don't shift all future
        // wakes by its dispatch delay. IRQ stamps take precedence.
        uint64_t phase=latch;
        if (!precise && pending && period==p && latch>=pending && latch-pending<p/2)
            phase=first ? pending : correct(pending+p,latch,p)-p;
        base=phase; period=p; first=false; pending=0;
    }
    uint64_t tick(uint64_t now,uint64_t next,uint64_t p) const {
        if (!base || !p || p!=period || now<base) return next;
        uint64_t age=0;
        absolutetime_to_nanoseconds(now-base,&age);
        if (age>50000000ull) return next;
        const uint64_t adjusted=correct(next,base,p);
        const uint64_t earliest=now+p/4+1;
        return adjusted<earliest ? earliest : adjusted;
    }
};
// Registry readers opt in for four seconds. Reuse the existing query and
// latch clocks so an expired window adds no new clock or register reads.
static uint64_t observeUntil;
static uint64_t stagedSamples, scanoutReleaseWithWaiters;
static inline bool observing(uint64_t at) {
    return at && at<__atomic_load_n(&observeUntil,__ATOMIC_ACQUIRE);
}
// The panel keeps scanning while a long GPU batch is in flight. Project
// just one additional interval, never using a late timer as a new origin.
// No estimate here may complete a fence or move buffer ownership.
static inline unsigned retryDelayUs(uint64_t now,uint64_t last,uint64_t p,const LatchClock &phase) {
    if (!phase.base || !p || phase.period!=p || phase.base>last || now<last ||
        last-phase.base>p/8 || now-phase.base>=2*p) return 0;
    const uint64_t age=now-phase.base;
    // If the observed latch and predicted phase straddle an edge, avoid
    // backing off on the wrong side of that edge.
    if (age>=p && now-last<p) return 0;
    uint64_t remaining=0;
    absolutetime_to_nanoseconds((age>=p ? 2*p : p)-age,&remaining);
    if (remaining>=3000000ull) return 2000;
    // Leave 750 us for programming and dispatch on a lost completion. A
    // single shorter check cannot recursively re-arm inside that margin.
    if (remaining>=1100000ull && remaining<1750000ull)
        return unsigned(remaining/1000)-750u;
    return 0;
}
// First per-surface query only. Validation timestamps are truncated to
// microseconds. An already queued frame contributes zero time to validation.
// A counter mismatch can occur before the software clock spans a full period,
// so keep those samples separate from either late category.
static inline void validationPhase(uint64_t acceptedUs, uint64_t latch, uint64_t query,
                                   uint64_t period, bool missed) {
    if (!acceptedUs || !latch || !period || query < latch || query - latch >= 4 * period) return;
    uint64_t queryNs=0, latchNs=0;
    absolutetime_to_nanoseconds(query,&queryNs);
    if (acceptedUs > queryNs/1000) return;
    absolutetime_to_nanoseconds(latch,&latchNs);
    const uint64_t at=acceptedUs*1000 > latchNs ? acceptedUs*1000 : latchNs;
    note(ToValidationNs,at-latchNs);
    note(FromValidationNs,queryNs-at);
    note(ValidationSamples);
    // Require a strict lead even after allowing for microsecond truncation.
    if (acceptedUs<latchNs/1000) note(ValidatedBeforeLatch);
    if (!missed) return;
    note(MissToValidationNs,at-latchNs);
    note(MissFromValidationNs,queryNs-at);
    if (query-latch >= period) {
        uint64_t periodNs=0;
        absolutetime_to_nanoseconds(period,&periodNs);
        note(at-latchNs >= periodNs ? MissValidationLate : MissQueryLate);
    }
    note(QueryMissSamples);
}
}

static __attribute__((minsize)) bool padSerializeSwapQueue(void *, void *, OSSerialize *serializer) {
    uint64_t ns, span;
    const uint64_t now=mach_absolute_time();
    nanoseconds_to_absolutetime(4000000000ull,&span);
    __atomic_store_n(&cai_timing::observeUntil,now+span,__ATOMIC_RELEASE);
    absolutetime_to_nanoseconds(now, &ns);
    // The provider keeps a lifetime high-water mark in microseconds at [3].
    // Only [4] is a gauge. Absent providers publish zeros.
    uint32_t scanWait[5]{};
    if (&opd2404_scanout_waits)
        for (unsigned i=0;i<5;++i)
            scanWait[i]=__atomic_load_n(opd2404_scanout_waits+i,__ATOMIC_RELAXED);
    const struct { const char *key; uint64_t value; } fields[] = {
        {"FrameInfoQueried", __atomic_load_n(&caiFrameInfoSeen, __ATOMIC_RELAXED)},
        {"UptimeNS", ns},
        {"OverlapEnabled", padOverlapEnabled()},
        {"Activated", __atomic_load_n(&opd2404_committed_swaps[0], __ATOMIC_RELAXED)},
        {"NextQueuedAtLatch", __atomic_load_n(&opd2404_committed_swaps[1], __ATOMIC_RELAXED)},
        {"StagedSamples",__atomic_load_n(&cai_timing::stagedSamples,__ATOMIC_RELAXED)},
        {"StagedAtLatch",__atomic_load_n(&cai_timing::totals[cai_timing::StagedAtLatch],__ATOMIC_RELAXED)},
        {"StagedOnly",__atomic_load_n(&cai_timing::totals[cai_timing::StagedOnly],__ATOMIC_RELAXED)},
        {"ScanoutWaitBlocked",scanWait[0]},
        {"ScanoutWaitReady",scanWait[1]},
        {"ScanoutWaitTimeout",scanWait[2]},
        {"ScanoutWaitMaxUs",scanWait[3]},
        {"ScanoutWaiters",scanWait[4]},
        {"ScanoutReleaseWithWaiters",__atomic_load_n(&cai_timing::scanoutReleaseWithWaiters,__ATOMIC_RELAXED)},
        {"ValidatedBeforeLatch",__atomic_load_n(&cai_timing::totals[cai_timing::ValidatedBeforeLatch],__ATOMIC_RELAXED)},
        {"FirstChecks",__atomic_load_n(&cai_timing::totals[cai_timing::FirstChecks],__ATOMIC_RELAXED)},
        {"FirstCheckNs",__atomic_load_n(&cai_timing::totals[cai_timing::FirstCheckNs],__ATOMIC_RELAXED)},
        {"FirstBusy",__atomic_load_n(&cai_timing::totals[cai_timing::FirstBusy],__ATOMIC_RELAXED)},
        {"FirstPending",__atomic_load_n(&cai_timing::totals[cai_timing::FirstPending],__ATOMIC_RELAXED)},
        {"FenceRetries",__atomic_load_n(&cai_timing::totals[cai_timing::FenceRetries],__ATOMIC_RELAXED)},
        {"FenceBackoff",__atomic_load_n(&cai_timing::totals[cai_timing::FenceBackoff],__ATOMIC_RELAXED)},
        {"FenceNearEdge",__atomic_load_n(&cai_timing::totals[cai_timing::FenceNearEdge],__ATOMIC_RELAXED)},
        {"ScopedFence",__atomic_load_n(&padDpuPerf.precise,__ATOMIC_RELAXED)},
        {"ScopedShorter",__atomic_load_n(&padDpuPerf.skipped,__ATOMIC_RELAXED)},
        {"ScopedPending",__atomic_load_n(&padDpuPerf.pendingExact,__ATOMIC_RELAXED)},
        {"GlobalFence",__atomic_load_n(&padDpuPerf.global,__ATOMIC_RELAXED)},
        {"GlobalPending",__atomic_load_n(&padDpuPerf.pendingGlobal,__ATOMIC_RELAXED)},
        {"ScopedBusy",__atomic_load_n(&padDpuPerf.deferred,__ATOMIC_RELAXED)},
        {"NoSnapshot",__atomic_load_n(&padDpuPerf.noSnapshot,__ATOMIC_RELAXED)},
        {"GateWake",__atomic_load_n(&opd2404_fence_gate[0],__ATOMIC_RELAXED)},
        {"GateMiss",__atomic_load_n(&opd2404_fence_gate[1],__ATOMIC_RELAXED)},
        {"OwnerChanged", __atomic_load_n(&opd2404_committed_swaps[2], __ATOMIC_RELAXED)},
        {"PaceRecheck",__atomic_load_n(&cai_timing::totals[cai_timing::Recheck],__ATOMIC_RELAXED)},
        {"PaceFound",__atomic_load_n(&cai_timing::totals[cai_timing::Found],__ATOMIC_RELAXED)},
        {"PaceInterrupt",__atomic_load_n(&cai_timing::totals[cai_timing::Interrupt],__ATOMIC_RELAXED)},
        {"PacePhaseArm",__atomic_load_n(&cai_timing::totals[cai_timing::PhaseArm],__ATOMIC_RELAXED)},
        {"PacePhaseFine",__atomic_load_n(&cai_timing::totals[cai_timing::PhaseFine],__ATOMIC_RELAXED)},
        {"PacePhaseIrq",__atomic_load_n(&cai_timing::totals[cai_timing::PhaseIrq],__ATOMIC_RELAXED)},
        {"PacePhaseFirst",__atomic_load_n(&cai_timing::totals[cai_timing::PhaseFirst],__ATOMIC_RELAXED)},
        {"PacePhasePoll",__atomic_load_n(&cai_timing::totals[cai_timing::PhasePoll],__ATOMIC_RELAXED)},
        {"PacePhaseAdjust",__atomic_load_n(&cai_timing::totals[cai_timing::PhaseAdjust],__ATOMIC_RELAXED)},
        {"PaceTouchPairs",__atomic_load_n(&cai_timing::totals[cai_timing::TouchPairs],__ATOMIC_RELAXED)},
        {"PaceTouchGaps",__atomic_load_n(&cai_timing::totals[cai_timing::TouchGaps],__ATOMIC_RELAXED)},
        {"PaceTouchPre",__atomic_load_n(&cai_timing::totals[cai_timing::TouchPre],__ATOMIC_RELAXED)},
        {"PaceTouchWait",__atomic_load_n(&cai_timing::totals[cai_timing::TouchWait],__ATOMIC_RELAXED)},
        {"PaceClient0",__atomic_load_n(&cai_timing::totals[cai_timing::Client0],__ATOMIC_RELAXED)},
        {"PaceClient5",__atomic_load_n(&cai_timing::totals[cai_timing::Client5],__ATOMIC_RELAXED)},
        {"ALSCount",cai_sensor_metric(0)},
        {"AccelCount",cai_sensor_metric(1)},
        {"GyroCount",cai_sensor_metric(2)},
        {"MagCount",cai_sensor_metric(3)},
        {"HallCount",cai_sensor_metric(4)},
        {"SensorStage",cai_sensor_metric(5)},
        {"RPCStage",cai_sensor_metric(6)},
        {"PoseEpoch",cai_sensor_metric(7)},
        {"AccelHID",cai_hid_metric(0)},
        {"AccelReports",cai_hid_metric(1)},
        {"AccelErrors",cai_hid_metric(2)},
        {"OrientationHID",cai_hid_metric(4)},
        {"OrientationReports",cai_hid_metric(5)},
        {"OrientationErrors",cai_hid_metric(6)},
        {"GyroHID",cai_hid_metric(8)},
        {"GyroReports",cai_hid_metric(9)},
        {"GyroErrors",cai_hid_metric(10)},
        {"MagHID",cai_hid_metric(12)},
        {"MagReports",cai_hid_metric(13)},
        {"MagErrors",cai_hid_metric(14)},
        {"MagCalCount",cai_sensor_metric(8)},
        {"GameRVCount",cai_sensor_metric(9)},
        {"RotvCount",cai_sensor_metric(10)},
        {"Spu6HID",cai_hid_metric(16)},
        {"Spu6Reports",cai_hid_metric(17)},
        {"Spu6Errors",cai_hid_metric(18)},
        {"Spu9HID",cai_hid_metric(20)},
        {"Spu9Reports",cai_hid_metric(21)},
        {"Spu9Errors",cai_hid_metric(22)},
        {"AopCompassHID",cai_hid_metric(24)},
        {"AopCompassReports",cai_hid_metric(25)},
        {"AopCompassErrors",cai_hid_metric(26)},
        {"SpuGyroHID",cai_hid_metric(28)},
        {"SpuGyroReports",cai_hid_metric(29)},
        {"SpuGyroErrors",cai_hid_metric(30)},
        {"EdgeInstalled",cai_hid_metric(32)},
        {"Contacts",cai_hid_metric(33)},
        {"EdgeContacts",cai_hid_metric(34)},
        {"EdgeSkipped",cai_hid_metric(35)},
        {"AudioStage",cai_audio_metric(0)},
        {"MicStage",cai_audio_metric(1)},
        {"CaptureStage",cai_audio_metric(2)},
        {"CaptureStarts",cai_audio_metric(3)},
        {"CaptureBuffers",cai_audio_metric(4)},
        {"CaptureSubmitErrors",cai_audio_metric(5)},
        {"CaptureStops",cai_audio_metric(6)},
        {"CalendarSource",cai_clock_metric(0)},
        {"CalendarStore",cai_clock_metric(1)},
        {"PosterLaunches",cai_poster_metric(0)},
        {"PosterBackground",cai_poster_metric(1)},
        {"PosterFloating",cai_poster_metric(2)},
        {"PosterLake",cai_poster_metric(3)},
        {"PosterSmallBackground",cai_poster_metric(4)},
        {"PosterSmallFloating",cai_poster_metric(5)},
        {"PosterSmallLake",cai_poster_metric(6)},
        {"CaptureRequests",cai_audio_metric(7)},
        {"CaptureRejected",cai_audio_metric(8)},
        {"CaptureStale",cai_audio_metric(9)},
        {"CaptureBadAddress",cai_audio_metric(10)},
        {"CaptureBadSize",cai_audio_metric(11)},
        {"CaptureLowEcho",cai_audio_metric(12)},
        {"CaptureLastStatus",cai_audio_metric(13)},
        {"SnapshotLookups",cai_poster_metric(7)},
        {"SnapshotCreates",cai_poster_metric(8)},
        {"SnapshotRenames",cai_poster_metric(9)},
        {"SnapshotDeletes",cai_poster_metric(10)},
        {"PaceEdge",__atomic_load_n(&cai_timing::totals[cai_timing::Edge],__ATOMIC_RELAXED)},
        {"PaceStamp",__atomic_load_n(&cai_timing::totals[cai_timing::Stamp],__ATOMIC_RELAXED)},
        {"PaceSoftware",__atomic_load_n(&cai_timing::totals[cai_timing::Software],__ATOMIC_RELAXED)},
        {"PaceHardware",__atomic_load_n(&cai_timing::totals[cai_timing::Hardware],__ATOMIC_RELAXED)},
        {"PaceLate",__atomic_load_n(&cai_timing::totals[cai_timing::Late],__ATOMIC_RELAXED)},
        {"PaceWake",__atomic_load_n(&cai_timing::totals[cai_timing::Wake],__ATOMIC_RELAXED)},
        {"PaceWaitNs",__atomic_load_n(&cai_timing::totals[cai_timing::WaitNs],__ATOMIC_RELAXED)},
        {"PaceReadyNs",__atomic_load_n(&cai_timing::totals[cai_timing::ReadyNs],__ATOMIC_RELAXED)},
        {"PaceProgramNs",__atomic_load_n(&cai_timing::totals[cai_timing::ProgramNs],__ATOMIC_RELAXED)},
        {"PaceAfterNs",__atomic_load_n(&cai_timing::totals[cai_timing::AfterNs],__ATOMIC_RELAXED)},
        {"PaceSamples",__atomic_load_n(&cai_timing::totals[cai_timing::Samples],__ATOMIC_RELAXED)},
        {"PaceQueryNs",__atomic_load_n(&cai_timing::totals[cai_timing::QueryNs],__ATOMIC_RELAXED)},
        {"PacePhases",__atomic_load_n(&cai_timing::totals[cai_timing::Phases],__ATOMIC_RELAXED)},
        {"PaceValidationSamples",__atomic_load_n(&cai_timing::totals[cai_timing::ValidationSamples],__ATOMIC_RELAXED)},
        {"PaceToValidationNs",__atomic_load_n(&cai_timing::totals[cai_timing::ToValidationNs],__ATOMIC_RELAXED)},
        {"PaceFromValidationNs",__atomic_load_n(&cai_timing::totals[cai_timing::FromValidationNs],__ATOMIC_RELAXED)},
        {"PaceQueryMissSamples",__atomic_load_n(&cai_timing::totals[cai_timing::QueryMissSamples],__ATOMIC_RELAXED)},
        {"PaceMissToValidationNs",__atomic_load_n(&cai_timing::totals[cai_timing::MissToValidationNs],__ATOMIC_RELAXED)},
        {"PaceMissFromValidationNs",__atomic_load_n(&cai_timing::totals[cai_timing::MissFromValidationNs],__ATOMIC_RELAXED)},
        {"PaceMissValidationLate",__atomic_load_n(&cai_timing::totals[cai_timing::MissValidationLate],__ATOMIC_RELAXED)},
        {"PaceMissQueryLate",__atomic_load_n(&cai_timing::totals[cai_timing::MissQueryLate],__ATOMIC_RELAXED)},
        {"PaceDispatch",__atomic_load_n(&opd2404_fence_dispatch[0],__ATOMIC_RELAXED)},
        {"PaceDispatchUs",__atomic_load_n(&opd2404_fence_dispatch[1],__ATOMIC_RELAXED)},
        {"PaceCrossed",__atomic_load_n(&opd2404_fence_dispatch[2],__ATOMIC_RELAXED)},
    };
    // The boot snapshot is immutable after publication. No VFS calls here.
    static const char *const keys[] = {
        "LSReady","LSViews","LSPersistState","LSPersistHeader","LSWriteBack","LSPersistErrors",
        "LSCandidates","LSMain","LSMinBytes","LSMaxBytes","LSParents","LSDirty",
        "LSErrors","LSRemoved","LSAppFS","LSAppFile"
    };
    static_assert(sizeof(keys)/sizeof(keys[0]) == sizeof(cai_ls_boot_stats)/sizeof(cai_ls_boot_stats[0]));
    const unsigned nkeys = __atomic_load_n(&cai_ls_boot_stats[0], __ATOMIC_ACQUIRE) ? sizeof(keys)/sizeof(keys[0]) : 0;
    OSSharedPtr<OSDictionary> sample(OSDictionary::withCapacity(sizeof(fields) / sizeof(fields[0])+nkeys), OSNoRetain);
    if (!sample) return false;
    for (const auto &field : fields) {
        OSSharedPtr<OSNumber> value(OSNumber::withNumber(field.value, 64), OSNoRetain);
        if (!value || !sample->setObject(field.key, value.get())) return false;
    }
    for (unsigned i=0; i<nkeys; ++i) {
        OSSharedPtr<OSNumber> value(OSNumber::withNumber(cai_ls_boot_stats[i], 64), OSNoRetain);
        if (!value || !sample->setObject(keys[i], value.get())) return false;
    }
    return sample->serialize(serializer);
}
#else
static bool padOverlapEnabled() { return false; }
#endif

// Only the primary framebuffer gate publishes classified direct latches.
// One producer per stream (GPU submit lock or display gate). The IORegistry
// reader never takes either lock. Records contain integers only, no addresses.
// Allocate once on first registry read, like the board lifetime counters.
// A concurrent reader can lose a slot, never publish a torn observation.
namespace {
struct R5FrameTrace {
    static constexpr unsigned depth = 192;
    struct Row { uint64_t serial, words[6]; };
    static_assert(sizeof(Row) == 56);
    struct Storage { Row rows[depth]; };
    Storage *storage;
    static inline uint64_t ns(uint64_t t) {
        uint64_t v = 0;
        absolutetime_to_nanoseconds(t, &v);
        return v;
    }
    void record(uint64_t id, uint64_t a, uint64_t b, uint64_t c,
                uint64_t d, uint64_t e, uint64_t f) {
        Storage *p = __atomic_load_n(&storage, __ATOMIC_ACQUIRE);
        if (!p || !id) return;
        Row &r = p->rows[id % depth];
        const uint64_t fields[] = {a,b,c,d,e,f};
        __atomic_store_n(&r.serial, 0, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        for (unsigned i=0; i<6; ++i)
            __atomic_store_n(&r.words[i], fields[i], __ATOMIC_RELAXED);
        __atomic_store_n(&r.serial, id, __ATOMIC_RELEASE);
    }
    __attribute__((minsize,noinline)) void snapshot(OSDictionary *dst, const char *key) {
        Storage *p = __atomic_load_n(&storage, __ATOMIC_ACQUIRE);
        if (!p) {
            auto *made = static_cast<Storage *>(IOMallocData(sizeof(Storage)));
            if (!made) return;
            memset(made, 0, sizeof(Storage));
            if (!__atomic_compare_exchange_n(&storage, &p, made, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED))
                IOFreeData(made, sizeof(Storage));
            return; // Arming read. Nothing is required from the prior observation window.
        }
        auto *tmp = static_cast<Storage *>(IOMallocData(sizeof(Storage)));
        if (!tmp) return;
        for (unsigned i=0; i<depth; ++i) {
            const auto &src = p->rows[i];
            auto &r = tmp->rows[i];
            r.serial = __atomic_load_n(&src.serial, __ATOMIC_ACQUIRE);
            for (unsigned j=0; j<6; ++j)
                r.words[j] = __atomic_load_n(&src.words[j], __ATOMIC_RELAXED);
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            if (!r.serial || r.serial != __atomic_load_n(&src.serial, __ATOMIC_RELAXED))
                memset(&r, 0, sizeof(r));
        }
        OSData *data = OSData::withBytes(tmp, sizeof(Storage));
        IOFreeData(tmp, sizeof(Storage));
        if (data) {
            dst->setObject(key, data);
            data->release();
        }
    }
};
static R5FrameTrace r5FrameTrace;
}

static uint64_t r5AcceptedUs;
static uint32_t r5PendingProducer;
static bool r5Recheck;
extern "C" void r5SnapshotJobs(OSDictionary *dst);
static bool r5SerializeFrames(void *, void *, OSSerialize *serializer) {
    OSSharedPtr<OSDictionary> trace(OSDictionary::withCapacity(3), OSNoRetain);
    if (!trace) return false;
    r5SnapshotJobs(trace.get());
    r5FrameTrace.snapshot(trace.get(), "LatchTraceV1");
    return trace->serialize(serializer);
}
static uint32_t padScanoutGeneration;

// The stock display controller has one level summary (SPI 83). Subscribe to
// left DSI INTF_1 vblank (bit 27), optional external DP INTF_0 vblank (bit 25),
// INTF_0/1/2 underruns (bits 24/26/28, storm-guarded), and one-shot WB1/2 DONE (bits 1/4).
static constexpr unsigned padDisplayIntid = 32 + 83, padLeftVblank = 1u << 27, padExtVblank = 1u << 25;
static constexpr uint32_t padIntfUnderrun[3] = { 1u << 24, 1u << 26, 1u << 28 };
static constexpr uint32_t padAllUnderrun = (1u << 24) | (1u << 26) | (1u << 28);
static constexpr uint32_t padUnderrunStormLimit = 64u;
static struct {
    uint32_t underrun[3], underrunMasked, wbIrq, wbWake, wbTimeout;
} padIrqDiag;
// SPDX-License-Identifier: BSD-2-Clause-Patent

#include <stdint.h>
// Single writer on the primary framebuffer gate. Only cumulative counters
// are sampled outside the gate. No pixels, buffer addresses or MMIO reads.
struct CaiCadence {
    enum Index : unsigned { Visible, SameBuffers, NoSubmit, Touch, TouchNoSubmit,
                            Continuous, One, Two, Three, Long, Skew, Reset, N };
    uint32_t totals[N];
    uint32_t slots, jobs, left, right, rate;
    bool valid, touched;
    void add(unsigned i){__atomic_fetch_add(&totals[i],1u,__ATOMIC_RELAXED);}
    uint32_t get(unsigned i) const {return __atomic_load_n(&totals[i],__ATOMIC_RELAXED);}
    void note(bool visible,bool active,unsigned hz,uint32_t buffers,uint32_t submitted,
              uint32_t l,uint32_t r) {
        if (!visible || !hz){valid=false;return;}
        add(Visible);
        if(active)add(Touch);
        if(valid && rate==hz){
            if(slots==buffers){
                add(SameBuffers);
                if(jobs==submitted){add(NoSubmit);if(active)add(TouchNoSubmit);}
            }
            const uint32_t a=l-left,b=r-right;
            if(!a || !b || a>hz || b>hz)add(Reset);
            else {
                if(a!=b)add(Skew);
                if(active && touched){
                    add(Continuous);
                    const uint32_t ticks=a>b?a:b;
                    add(ticks==1?One:ticks==2?Two:ticks==3?Three:Long);
                }
            }
        }
        left=l;right=r;slots=buffers;jobs=submitted;rate=hz;touched=active;valid=true;
    }
};

extern "C" volatile uint32_t native_touch_contacts, native_adreno_method_stats[22][4];
static CaiCadence caiCadence;
static uint32_t caiFp16[4];
static uint64_t caiLatchNs;
static uint32_t caiGaps[5];
extern "C" void cai_dpu_health() {
    const auto &c=caiCadence;
    const auto read=[](const auto &x){return __atomic_load_n(&x,__ATOMIC_RELAXED);};
    if (padSwapProbesEnabled()) {
        IOLog("cai-scan: visible=%u same=%u quiet=%u touch=%u tq=%u intervals=%u gaps=%u/%u/%u/%u skew=%u reset=%u\n",
            c.get(c.Visible),c.get(c.SameBuffers),c.get(c.NoSubmit),c.get(c.Touch),c.get(c.TouchNoSubmit),
            c.get(c.Continuous),c.get(c.One),c.get(c.Two),c.get(c.Three),c.get(c.Long),c.get(c.Skew),c.get(c.Reset));
        const auto *q=opd2404_swap_queue;
        IOLog("cai-flow: count=%llu queued=%llu arrive_us=%llu validate_us=%llu depth=%llu mask=%u/%u/%u/%u gaps=%u/%u/%u/%u/%u\n",
            read(q[0]),read(q[1]),read(q[2]),read(q[3]),read(q[4]),
            read(caiFp16[0]),read(caiFp16[1]),read(caiFp16[2]),read(caiFp16[3]),
            read(caiGaps[0]),read(caiGaps[1]),read(caiGaps[2]),read(caiGaps[3]),read(caiGaps[4]));
    }
    IOLog("cai-queue: activated=%llu next=%llu lost=%llu canceled=%u retire_fail=%u gate=%u fallback=%u stale=%u\n",
        read(opd2404_committed_swaps[0]),read(opd2404_committed_swaps[1]),read(opd2404_committed_swaps[2]),
        read(opd2404_display_queue_events[1]),read(padDpuDiag.retireFailCount),read(opd2404_fence_gate[0]),
        read(opd2404_fence_gate[1]),read(padDpuDiag.staleTransRescued));
    const auto &p=padDpuPerf;
    IOLog("cai-panel: under=%u/%u mask=%u retry=%u rescued=%u stuck=%u reject=%u ubwc_err=%u/%u live_write=%u pending_write=%u\n",
          read(padIrqDiag.underrun[1]),read(padIrqDiag.underrun[2]),read(padIrqDiag.underrunMasked),
          read(p.retries),read(p.rescued),read(p.stuck),read(p.rejects),read(p.ubwcDataErrors),read(p.ubwcMetaErrors),
          read(padPlaneUse.onScreen),read(padPlaneUse.beforeLatch));
}

typedef void (*PadExtVblankCb)(uint64_t absTime, uint64_t contTime, void *ctx);
static struct {
    PadExtVblankCb cb;
    void *ctx;
    bool active;
    uint32_t count;
} padExtIrq;
static struct {
    IOSimpleLock *lock;
    IOTimerEventSource *source;
    IOInterruptEventSource *irqSource;
    IOInterruptEventSource *wbIrqSource;
    uint32_t wbDoneMask, wbDoneSeen;
    IOTimerEventSource *fenceTimer;
    IOInterruptEventSource *fenceSource;
    IOCommandGate *fenceGate;
    IOWorkLoop *fenceLoop;
    OSObject *fenceDisplay;
    IOCommandGate *hzGate;
    OSObject *hzDisplay;
    const OriginalLegacySwapRequest *fenceOwner;
    uint64_t nextWait, activeWait;
    uint32_t fenceTarget, issued, retired;
    uint64_t readyAt;
    uint32_t readyFrame[2];
    bool targetKnown, snapshotReady;
    volatile uint32_t *regs;
    IOMemoryMap *registerMap;
    uint64_t absolute, continuous;
    bool registered, active, failed, suspended;
} padVblank;

// The GPU worker reads this ticket before it samples both rings under its
// scheduler lock. A canceled or rearmed swap cannot inherit that sample.
extern "C" uint64_t opd2404_display_gpu_wait_ticket()
{
    return __atomic_load_n(&padVblank.activeWait, __ATOMIC_ACQUIRE);
}

static void padClearGpuWaitLocked()
{
    __atomic_store_n(&padVblank.activeWait, uint64_t(0), __ATOMIC_RELEASE);
    padVblank.fenceOwner = nullptr;
    padVblank.fenceTimer = nullptr;
    padVblank.snapshotReady = false;
}

extern "C" void opd2404_display_gpu_completed(uint64_t ticket, uint32_t issued, uint32_t retired)
{
    if (!ticket || ticket != opd2404_display_gpu_wait_ticket()) return;
    IOCommandGate *gate = nullptr;
    IOWorkLoop *loop = nullptr;
    OSObject *display = nullptr;
    const auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    if (ticket == __atomic_load_n(&padVblank.activeWait, __ATOMIC_RELAXED) &&
        (!padVblank.targetKnown || int32_t(retired - padVblank.fenceTarget) >= 0)) {
        padVblank.issued = issued;
        padVblank.retired = retired;
        padVblank.readyAt = mach_absolute_time();
        // Only PaceCrossed consumes these frame counters. The actual latch
        // and governor miss counters take independent samples on the gate.
        if (padSwapProbesEnabled() && !padVblank.suspended && padVblank.regs) {
            padVblank.readyFrame[0] = padVblank.regs[0x360ac / 4];
            padVblank.readyFrame[1] = padVblank.regs[0x370ac / 4];
        } else {
            padVblank.readyFrame[0] = padVblank.readyFrame[1] = 0u;
        }
        padVblank.snapshotReady = true;
        __atomic_store_n(&padVblank.activeWait, uint64_t(0), __ATOMIC_RELEASE);
        __atomic_add_fetch(&opd2404_gpu_fence_wakeups[1], 1u, __ATOMIC_RELAXED);
        if (PAD_DPU_FENCE_GATE && padVblank.fenceGate) {
            gate = padVblank.fenceGate;
            loop = padVblank.fenceLoop;
            display = padVblank.fenceDisplay;
            gate->retain();
            loop->retain();
            display->retain();
        } else if (padVblank.fenceSource)
            padVblank.fenceSource->interruptOccurred(nullptr, nullptr, 0);
        else
            padVblank.fenceTimer->setTimeoutUS(1);
    }
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
    if (gate) {
        // fencePass calls us from thread context after dropping both GPU locks.
        // Never re-enter an existing display transaction or wait for its gate.
        const auto result = loop->inGate() ? kIOReturnCannotLock :
            gate->attemptCommand(reinterpret_cast<void *>(uintptr_t(ticket)), gate);
        if (result != kIOReturnSuccess) {
            const auto flags = IOSimpleLockLockDisableInterrupt(padVblank.lock);
            if (padVblank.fenceGate == gate && padVblank.nextWait == ticket && padVblank.snapshotReady) {
                __atomic_fetch_add(&opd2404_fence_gate[1], 1u, __ATOMIC_RELAXED);
                if (padVblank.fenceSource && !padVblank.suspended) {
                    cai_timing::note(cai_timing::Interrupt);
                    padVblank.fenceSource->interruptOccurred(nullptr, nullptr, 0);
                } else if (padVblank.fenceTimer) {
                    padVblank.fenceTimer->setTimeoutUS(1);
                }
            }
            IOSimpleLockUnlockEnableInterrupt(padVblank.lock, flags);
        }
        gate->release();
        loop->release();
        display->release();
    }
}

static void padSuspendIrqs(bool suspend)
{
    if (!__atomic_load_n(&padVblank.lock, __ATOMIC_ACQUIRE)) return;
    const auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    if (suspend) {
        padVblank.suspended = true;
        if (padVblank.registered) armcpu_spi_mask(padDisplayIntid, true);
        if (padVblank.regs) {
            padVblank.regs[0x1010 / 4] = 0u;
            padVblank.regs[0x1018 / 4] = 0xffffffffu;
            __asm__ volatile("dsb sy" ::: "memory");
        }
        padVblank.active = false;
        padVblank.wbDoneMask = 0u;
        padClearGpuWaitLocked();
    } else {
        padVblank.suspended = false;
        if (padVblank.registered && !padVblank.failed) armcpu_spi_mask(padDisplayIntid, false);
    }
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
}

static void padSetVblankLocked(bool on)
{
    if (!padVblank.regs || padVblank.suspended) { if (!on) padVblank.active = false; return; }
    if (padVblank.active == on) return;
    auto *regs = padVblank.regs;
    const uint32_t mask = regs[0x1010 / 4];
    if (!on) regs[0x1010 / 4] = mask & ~padLeftVblank;
    regs[0x1018 / 4] = padLeftVblank;
    __asm__ volatile("dsb sy" ::: "memory");
    if (on) {
        regs[0x1010 / 4] = mask | padLeftVblank;
        __asm__ volatile("dsb sy" ::: "memory");
    }
    padVblank.active = on;
}

static void padSetUnderrunIrqLocked(uint32_t bits, bool on)
{
    if (!padVblank.regs || padVblank.suspended || !bits) return;
    auto *regs = padVblank.regs;
    bits &= padAllUnderrun;
    const uint32_t cur = regs[0x1010 / 4];
    if (!on) {
        regs[0x1010 / 4] = cur & ~bits;
        regs[0x1018 / 4] = bits;
        __asm__ volatile("dsb sy" ::: "memory");
        return;
    }
    if (padVblank.failed) return;
    // Skip any bit previously masked by the storm guard.
    bits &= ~__atomic_load_n(&padIrqDiag.underrunMasked, __ATOMIC_RELAXED);
    if (!bits) return;
    regs[0x1018 / 4] = bits;
    __asm__ volatile("dsb sy" ::: "memory");
    regs[0x1010 / 4] = cur | bits;
    __asm__ volatile("dsb sy" ::: "memory");
}

static void padArmWbIrq(uint32_t bits, bool on)
{
    if (!__atomic_load_n(&padVblank.lock, __ATOMIC_ACQUIRE)) return;
    const auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    auto *regs = padVblank.regs;
    if (regs && !padVblank.failed && !padVblank.suspended) {
        if (on) {
            padVblank.wbDoneSeen &= ~bits;
            padVblank.wbDoneMask |= bits;
            regs[0x1018 / 4] = bits;
            __asm__ volatile("dsb sy" ::: "memory");
            regs[0x1010 / 4] = regs[0x1010 / 4] | bits;
            __asm__ volatile("dsb sy" ::: "memory");
        } else {
            regs[0x1010 / 4] = regs[0x1010 / 4] & ~bits;
            regs[0x1018 / 4] = bits;
            __asm__ volatile("dsb sy" ::: "memory");
            padVblank.wbDoneMask &= ~bits;
            padVblank.wbDoneSeen &= ~bits;
        }
    } else if (!on) {
        padVblank.wbDoneMask &= ~bits;
        padVblank.wbDoneSeen &= ~bits;
    }
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
}

static uint32_t padConsumeWbIrq()
{
    if (!__atomic_load_n(&padVblank.lock, __ATOMIC_ACQUIRE)) return 0u;
    const auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    const uint32_t seen = padVblank.wbDoneSeen;
    padVblank.wbDoneSeen = 0u;
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
    return seen;
}

extern "C" void opd2404_ext_vblank_register(void (*cb)(uint64_t, uint64_t, void *), void *ctx)
{
    if (!__atomic_load_n(&padVblank.lock, __ATOMIC_ACQUIRE)) {
        padExtIrq.cb = cb;
        padExtIrq.ctx = ctx;
        return;
    }
    const auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    padExtIrq.cb = cb;
    padExtIrq.ctx = ctx;
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
}

extern "C" void opd2404_ext_vblank_enable(bool on)
{
    if (!__atomic_load_n(&padVblank.lock, __ATOMIC_ACQUIRE)) {
        padExtIrq.active = on;
        return;
    }
    const auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    auto *regs = padVblank.regs;
    if (regs && !padVblank.failed && !padVblank.suspended) {
        const uint32_t mask = regs[0x1010 / 4];
        if (!on) regs[0x1010 / 4] = mask & ~padExtVblank;
        regs[0x1018 / 4] = padExtVblank;
        __asm__ volatile("dsb sy" ::: "memory");
        if (on) {
            regs[0x1010 / 4] = mask | padExtVblank;
            __asm__ volatile("dsb sy" ::: "memory");
        }
        padSetUnderrunIrqLocked(padIntfUnderrun[0], on);
    }
    padExtIrq.active = on;
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
}

extern "C" uint32_t opd2404_ext_vblank_count(void)
{
    return __atomic_load_n(&padExtIrq.count, __ATOMIC_RELAXED);
}

static void padDisplayIrq(void *)
{
    const auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    auto *regs = padVblank.regs;
    bool handled = false;
    PadExtVblankCb extCb = nullptr;
    void *extCtx = nullptr;
    uint64_t extAbs = 0, extCont = 0;
    if (regs && !padVblank.suspended) {
        const uint32_t activeStatus = regs[0x1014 / 4] & regs[0x1010 / 4];
        if (padVblank.source && padVblank.active && (activeStatus & padLeftVblank)) {
            padVblank.absolute = mach_absolute_time();
            padVblank.continuous = mach_continuous_time();
            regs[0x1018 / 4] = padLeftVblank;
            __asm__ volatile("dsb sy" ::: "memory");
            ++opd2404_vblank_stats[1];
            if (padVblank.irqSource)
                padVblank.irqSource->interruptOccurred(nullptr, nullptr, 0);
            else
                padVblank.source->setTimeoutUS(1);
            handled = true;
        }
        if (padExtIrq.active && (activeStatus & padExtVblank)) {
            extAbs = mach_absolute_time();
            extCont = mach_continuous_time();
            regs[0x1018 / 4] = padExtVblank;
            __asm__ volatile("dsb sy" ::: "memory");
            __atomic_fetch_add(&padExtIrq.count, 1u, __ATOMIC_RELAXED);
            extCb = padExtIrq.cb;
            extCtx = padExtIrq.ctx;
            handled = true;
        }
        if (activeStatus & padAllUnderrun) {
            const uint32_t ur = activeStatus & padAllUnderrun;
            regs[0x1018 / 4] = ur;
            uint32_t stormMask = 0u;
            for (unsigned i = 0; i < 3u; ++i) {
                if (!(ur & padIntfUnderrun[i])) continue;
                const uint32_t cnt = __atomic_add_fetch(&padIrqDiag.underrun[i], 1u, __ATOMIC_RELAXED);
                if (cnt >= padUnderrunStormLimit) stormMask |= padIntfUnderrun[i];
            }
            if (stormMask) {
                regs[0x1010 / 4] = regs[0x1010 / 4] & ~stormMask;
                __atomic_fetch_or(&padIrqDiag.underrunMasked, stormMask, __ATOMIC_RELAXED);
            }
            __asm__ volatile("dsb sy" ::: "memory");
            handled = true;
        }
        if (padVblank.wbDoneMask && (activeStatus & padVblank.wbDoneMask)) {
            const uint32_t hit = activeStatus & padVblank.wbDoneMask;
            regs[0x1010 / 4] = regs[0x1010 / 4] & ~hit;
            regs[0x1018 / 4] = hit;
            __asm__ volatile("dsb sy" ::: "memory");
            padVblank.wbDoneSeen |= hit;
            padVblank.wbDoneMask &= ~hit;
            __atomic_fetch_add(&padIrqDiag.wbIrq, 1u, __ATOMIC_RELAXED);
            if (padVblank.wbIrqSource)
                padVblank.wbIrqSource->interruptOccurred(nullptr, nullptr, 0);
            handled = true;
        }
        if (!handled && regs[0x10 / 4]) {
            // An unhandled subcontroller owns this assertion. Mask our exclusive
            // GIC route without acknowledging another peripheral's status.
            padVblank.failed = true;
            padSetVblankLocked(false);
            regs[0x1010 / 4] = regs[0x1010 / 4] & ~(padExtVblank | padAllUnderrun | padVblank.wbDoneMask);
            padVblank.wbDoneMask = 0u;
            padExtIrq.active = false;
            armcpu_spi_mask(padDisplayIntid, true);
            ++opd2404_vblank_stats[4];
        }
    }
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
    if (extCb) {
        extCb(extAbs, extCont, extCtx);
    }
}

static int padIssuePanelCommand(PadPanelOp op, unsigned value, PadWbTarget *target=nullptr, unsigned *confirmed=nullptr)
{
    if (!__atomic_load_n(&padVblank.lock, __ATOMIC_ACQUIRE)) return -2;
    IOCommandGate *gate = nullptr;
    OSObject *display = nullptr;
    const auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    if (padVblank.hzGate && padVblank.hzDisplay) {
        gate = padVblank.hzGate;
        display = padVblank.hzDisplay;
        gate->retain();
        display->retain();
    }
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
    if (!gate) return -2;
    IOReturn rc;
    for (;;) {
        rc=gate->runCommand(reinterpret_cast<void *>(uintptr_t(value)),
                            reinterpret_cast<void *>(uintptr_t(op)),target,confirmed);
        if (op!=PadCapture || rc!=kIOReturnSuccess || !target || target->phase==PadWbTarget::Done)
            break;
        if (target->phase==PadWbTarget::Prime) target->prepare();
        else if (target->phase==PadWbTarget::Read) target->readback(value&4u);
        else { rc=kIOReturnInternalError; break; }
    }
    gate->release();
    display->release();
    return rc == kIOReturnSuccess ? 0 : int(rc);
}
extern "C" IOReturn opd2404_panel_apply_hz(unsigned hz, unsigned *confirmed) {
    if (!confirmed || (hz!=60 && hz!=120 && hz!=144)) return kIOReturnBadArgument;
    *confirmed=0;
    const int rc=padIssuePanelCommand(PadSetRefresh,hz,nullptr,confirmed);
    return rc==-2 ? kIOReturnNotReady : IOReturn(rc);
}
extern "C" int opd2404_panel_set_hz(int hz) {
    bool known = hz == 0;
    for (const auto &m : padPanelModes) if (unsigned(hz) == m.hz) known = true;
    return known ? padIssuePanelCommand(PadSetRefresh, unsigned(hz)) : -1;
}
extern "C" int opd2404_panel_set_cabc(unsigned mode) {
    return mode<4 ? padIssuePanelCommand(PadSetCabc,mode) : -1;
}
extern "C" int opd2404_dpu_capture(unsigned tap, uint16_t *pixels, unsigned w, unsigned h) {
    PadWbTarget target{pixels,w,h};
    return tap<6 ? padIssuePanelCommand(PadCapture,tap,&target) : -1;
}
extern "C" int opd2404_dpu_cold_reset_run(void) {
    return padIssuePanelCommand(PadColdReset, 0);
}
extern "C" int opd2404_dpu_set_hsic_run(uint32_t packed) {
    return padIssuePanelCommand(PadSetHsic, packed);
}
extern "C" int opd2404_dpu_set_dither_run(unsigned mode) {
    return mode <= 3u ? padIssuePanelCommand(PadSetDither, mode) : -1;
}
extern "C" int opd2404_dpu_set_igc_run(unsigned mode) {
    return mode <= 2u ? padIssuePanelCommand(PadSetIgc, mode) : -1;
}
extern "C" int opd2404_dpu_set_gamut_run(unsigned mode) {
    return mode <= 2u ? padIssuePanelCommand(PadSetGamut, mode) : -1;
}
extern "C" int opd2404_dpu_set_dim_run(uint32_t argb) {
    return padIssuePanelCommand(PadSetDim, argb);
}
static bool padRmReleaseDpCb(void) {
    return padIssuePanelCommand(PadReleaseDma45, 0u) == 0;
}

extern "C" __attribute__((minsize)) int opd2404_dpu_regs_report(char *buf, size_t size)
{
    if (!buf || size < 64) return 0;
    IOMemoryMap *map = nullptr;
    if (__atomic_load_n(&padVblank.lock, __ATOMIC_ACQUIRE)) {
        const auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
        map=padVblank.registerMap;
        if (map) map->retain();
        IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
    }
    if (!map) {
        snprintf(buf, size, "dpu_regs: unmapped\n");
        return 1;
    }
    OSSharedPtr<IOMemoryMap> hold(map, OSNoRetain);
    volatile uint32_t *r = reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress());
    auto rd = [&](unsigned off) -> uint32_t { return r[off / 4]; };
    size_t n = 0;
    auto app = [&](const char *fmt, ...) __attribute__((format(printf, 2, 3))) {
        if (n + 1 >= size) return;
        va_list ap;
        va_start(ap, fmt);
        int w = vsnprintf(buf + n, size - n, fmt, ap);
        va_end(ap);
        if (w > 0) n += (size_t(w) < size - n) ? size_t(w) : (size - n - 1);
    };
    const bool busLive = opd2404_dpu_bus_live();
    if (n + 256 < size) n += opd2404_dpu_power_report(buf + n, size - n);
    if (!busLive) {
        app("IRQ_DIAG: underrun=(%u,%u,%u) masked=%#x wb_irq=%u wb_wake=%u wb_to=%u\n",
            padIrqDiag.underrun[0], padIrqDiag.underrun[1], padIrqDiag.underrun[2],
            padIrqDiag.underrunMasked, padIrqDiag.wbIrq, padIrqDiag.wbWake, padIrqDiag.wbTimeout);
        app("MDSS: powered off\n");
        return 1;
    }
    const uint32_t st = &native_ufs_dpu_state ? native_ufs_dpu_state : 0u;
    const uint32_t sctlr = &native_ufs_dpu_live ? native_ufs_dpu_live(0) : 0xffffffffu;
    const uint32_t fsr = &native_ufs_dpu_live ? native_ufs_dpu_live(1) : 0xffffffffu;
    app("SMMU: state=%#x sctlr=%#x fsr=%#x boot_underrun=(%u,%u) ubwc=(mode=%d flips=%u)\n",
        st, sctlr, fsr, padDpuDiag.bootUnderrun[0], padDpuDiag.bootUnderrun[1],
        __atomic_load_n(&opd2404_dpu_ubwc_scanout, __ATOMIC_RELAXED),
        __atomic_load_n(&opd2404_dpu_ubwc_flips, __ATOMIC_RELAXED));
    if (&native_ufs_dpu_smmu_info) {
        uint32_t si[6] = {};
        native_ufs_dpu_smmu_info(si);
        app("SMMU_INFO: slots=%u slot_bytes=%#x cold=%u tlb_range=%u tlb_all=%u rearm=%u\n",
            si[0], si[1], si[2], si[3], si[4], si[5]);
    }
    app("IRQ_DIAG: underrun=(%u,%u,%u) masked=%#x wb_irq=%u wb_wake=%u wb_to=%u en=%#x st=%#x\n",
        padIrqDiag.underrun[0], padIrqDiag.underrun[1], padIrqDiag.underrun[2],
        padIrqDiag.underrunMasked, padIrqDiag.wbIrq, padIrqDiag.wbWake, padIrqDiag.wbTimeout,
        rd(0x1010), rd(0x1014));
    app("SWAP_STAT: val=%u kick=%u busy=%u notrdy=%u unval=%u fwait=%u ret=%u maxval=%u | qev=(tm=%u clr=%u cnt=%u) flip=(st=%u sub=%u lat=%u late=%u) dir_fwait=(cnt=%u slow=%u) rescue=(stale=%u retfail=%u unval=%u:%#x/%#x/%#x)\n",
        native_legacy_swapstat[0], native_legacy_swapstat[1], native_legacy_swapstat[2],
        native_legacy_swapstat[3], native_legacy_swapstat[4], native_legacy_swapstat[6],
        native_legacy_swapstat[11], native_legacy_swapstat[15],
        opd2404_display_queue_events[0], opd2404_display_queue_events[1], opd2404_display_queue_events[2],
        opd2404_flip_stats[0], opd2404_flip_stats[1], opd2404_flip_stats[2], opd2404_flip_stats[3],
        native_legacy_direct[9], native_legacy_direct[12],
        padDpuDiag.staleTransRescued, padDpuDiag.retireFailCount, padDpuDiag.unvalReqCount,
        padDpuDiag.unvalMeta[0], padDpuDiag.unvalMeta[1], padDpuDiag.unvalMeta[2]);
    app("PANEL: hz=%d measured_mHz=%u/%u tx=%u errors=%u packet=%#x rollback=%u/%u ack=%#x/%#x standby=%u resume=%u reinit=%u esd=%u/%u/%u\n",
        opd2404_panel_active_hz, padPanelDiag.measuredMilliHz[0], padPanelDiag.measuredMilliHz[1],
        padPanelDiag.txPackets, padPanelDiag.txErrors, padPanelDiag.failedPacket, padPanelDiag.rollback,
        padPanelDiag.rollbackFailures, padPanelDiag.ack[0], padPanelDiag.ack[1],
        padPanelDiag.standby, padPanelDiag.resume, padPanelDiag.reinit, padPanelDiag.esd, padPanelDiag.esdFlags, padPanelDiag.esdFailures);
    app("PANEL_IO: failed=%u mHz=%u cfg=%#x/%#x io=%#x/%#x reset=%#x\n", padPanelDiag.failure,
        padPanelDiag.failedRate, padPanelDiag.esdCfg[0], padPanelDiag.esdCfg[1], padPanelDiag.esdIo[0],
        padPanelDiag.esdIo[1], padPanelDiag.resetCfg);
    app("DPU_PATH: precise=%u bypassed=%u global=%u scaled_ubwc=%u rejected=%u reflushed=%u rescued=%u stuck=%u\n",
        padDpuPerf.precise, padDpuPerf.skipped, padDpuPerf.global, padDpuPerf.scaledUbwc,
        padDpuPerf.rejects, padDpuPerf.retries, padDpuPerf.rescued, padDpuPerf.stuck);
    app("PLANES: layers=%u/%u/%u/%u nv12=%u p010=%u rgb10=%u fp16=%u hdr=%u csc=%u scaled=%u no_route=%u\n",
        padDpuPerf.layers[1],padDpuPerf.layers[2],padDpuPerf.layers[3],padDpuPerf.layers[4],
        padDpuPerf.video8,padDpuPerf.video10,padDpuPerf.fmt10,padDpuPerf.fmtFp16,padDpuPerf.fmtHdr,
        padDpuPerf.csc,padDpuPerf.scaled,padDpuPerf.noRoute);
    app("RM: borrow=%u dma45=%u mr=%u rel=%u flip=%u bg=%#x dim=%#x\n",
        padDpuPerf.rmBorrows,padDpuPerf.rmDma45,padDpuPerf.rmMultiRect,padDpuPerf.rmReleases,
        padDpuPerf.flipFlips,padDpuPerf.bgArgb,padDpuPerf.dimArgb);
    app("FENCE_FALLBACK: off=%u plan=%u slot=%u descriptor=%u layout=%u empty=%u lock=%u alias=%u pages=%u "
        "unavailable=%u key=%u incomplete=%u epoch=%u pending_global=%u pending_precise=%u no_snapshot=%u\n",
        padDpuPerf.noSurface,padDpuPerf.noPlan,padDpuPerf.newSlot,padDpuPerf.descriptor,padDpuPerf.companion,
        padDpuPerf.empty,padDpuPerf.refused[3],padDpuPerf.refused[4],padDpuPerf.lastAliases,
        padDpuPerf.refused[5],padDpuPerf.refused[6],padDpuPerf.refused[7],padDpuPerf.refused[8],
        padDpuPerf.pendingGlobal,padDpuPerf.pendingExact,padDpuPerf.noSnapshot);
    app("FENCE_RETRY: deferred=%u idle=%u scoped_wake=%u shortened=%u global_wake=%u scoped_timer=%u\n",
        padDpuPerf.deferred,padDpuPerf.idleWake,padDpuPerf.resolvedWake,padDpuPerf.shortWake,
        padDpuPerf.globalWake,padDpuPerf.resolvedTimer);
    if (&opd2404_dpu_proofs) {
        app("FENCE_PAGES: cached=%u walked=%u single_conflict=%u\n",
            __atomic_load_n(opd2404_dpu_proofs,__ATOMIC_RELAXED),
            __atomic_load_n(opd2404_dpu_proofs+1,__ATOMIC_RELAXED),
            __atomic_load_n(opd2404_dpu_proofs+2,__ATOMIC_RELAXED));
    }
    if (&opd2404_manifest_diag) {
        uint32_t v[14];
        for (unsigned i=0; i<14; ++i) v[i]=__atomic_load_n(opd2404_manifest_diag+i,__ATOMIC_RELAXED);
        app("MANIFEST: issued=%u missing=%u partial=%u reasons=%#x collect_failed=%u collected=%u max_targets=%u alias=%u\n",
            v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[7]);
        app("FENCE_SCOPED: unrelated=%u different=%u unproven=%u partial_maps=%u ws_maps=%u small_maps=%u "
            "last_bytes=%u last_access=%u current_pages=%u\n",padDpuPerf.unrelated,padDpuPerf.refused[9],
            padDpuPerf.refused[10],v[8],v[9],v[10],v[11],v[12],v[13]);
    }
    for (unsigned kind=0;kind<3;++kind) {
        for (unsigned fast=0;fast<2;++fast) {
            const auto &p=padPrograms[kind][fast];
            uint64_t ns=0;
            absolutetime_to_nanoseconds(__atomic_load_n(&p.ticks,__ATOMIC_RELAXED),&ns);
            app("DPU_PROGRAM: kind=%s path=%s calls=%llu writes=%llu ns=%llu\n",
                kind==0?"rgb":(kind==1?"scaled":"video"),fast?"address":"full",
                static_cast<unsigned long long>(__atomic_load_n(&p.calls,__ATOMIC_RELAXED)),
                static_cast<unsigned long long>(__atomic_load_n(&p.writes,__ATOMIC_RELAXED)),
                static_cast<unsigned long long>(ns));
        }
    }
    app("SCALED_SOURCE: fourcc=%#x width=%u height=%u pitch=%u\n",
        padDpuPerf.scaledFormat,padDpuPerf.scaledWidth,padDpuPerf.scaledHeight,padDpuPerf.scaledPitch);
    app("UBWC_TOP: decoder=%#x dt=%#x boot=%#x/%#x/%#x active=%#x/%#x/%#x configured=%u rejected=%u ready=%u\n",
        padUbwcDiag.decoder,padUbwcVersion,padUbwcDiag.boot[0],padUbwcDiag.boot[1],padUbwcDiag.boot[2],
        rd(0x144),rd(0x150),rd(0x154),padUbwcDiag.configured,padUbwcDiag.rejected,opd2404_dpu_ubwc_ready());
    app("UBWC_STATUS: checks=%u data_errors=%u meta_errors=%u last_data=%#x last_meta=%#x pipes=%#x\n",
        padDpuPerf.ubwcSamples,padDpuPerf.ubwcDataErrors,padDpuPerf.ubwcMetaErrors,
        padDpuPerf.ubwcLastData,padDpuPerf.ubwcLastMeta,padDpuPerf.ubwcErrorPipes);
    app("PLANE_USE: armed=%u repeated=%u writes=%u live_write=%u pending_write=%u anchor_write=%u unknown=%u linear=%u reserved=%u canceled=%u\n",
        padPlaneUse.armed,padPlaneUse.repeated,padPlaneUse.writes,padPlaneUse.onScreen,
        padPlaneUse.beforeLatch,padPlaneUse.onAnchor,padPlaneUse.unknown,
        padPlaneUse.linear,padPlaneUse.reserved,padPlaneUse.canceled);
    if (&opd2404_scanout_waits) {
        uint32_t w[7];
        for (unsigned i=0;i<7;++i) w[i]=__atomic_load_n(opd2404_scanout_waits+i,__ATOMIC_RELAXED);
        app("SCAN_WAIT: blocked=%u ready=%u timeout=%u max_us=%u sleepers=%u epochs=%u drained=%u\n",
            w[0],w[1],w[2],w[3],w[4],w[5],w[6]);
    }
    if (&opd2404_alias_writes)
        app("SCAN_ALIAS: checked=%u blocked=%u\n",
            __atomic_load_n(opd2404_alias_writes,__ATOMIC_RELAXED),
            __atomic_load_n(opd2404_alias_writes+1,__ATOMIC_RELAXED));
    app("DSC: valid=%#x match=%#x synth=%u restored=%u pps=%u errors=%u\n",
        padDscDiag.qualified,padDscDiag.computedMatch,padDscDiag.synthesized,
        padDscDiag.restored,padDscDiag.sent,padDscDiag.errors);
    for (unsigned i=0;i<4;++i) {
        auto lane=pad_dpu::dsc::snapshot(rd,i);
        app("DSC%u: cmn=%#x flow=%#x mux=%#x cfg=%#x compression=%#x picture=%#x slice=%#x chunk=%u\n",
            i,lane.cmnMain,lane.dataFlow,lane.mux,lane.config,lane.fields[0],lane.fields[1],lane.fields[2],lane.fields[3]);
        if (i==0) {
            app("DSC_PROFILE:");
            for (auto v:lane.fields) app(" %x",v);
            app("\n");
        }
    }
    app("MODE_QUEUE: waited=%u timeout=%u\n",padPanelDiag.modeWaits,padPanelDiag.modeTimeouts);
    app("COLOR: gamma=%u mid=%u end=%u matrix=%u off=%u loc=%u fn=%u committed=%u failed=%u timeout=%u refused=%u\n",
        padColorDiag.gamma,padColorDiag.middle,padColorDiag.end,padColorDiag.matrices,padColorDiag.offsets,
        padColorDiag.loc,padColorDiag.func,padColorDiag.flushed,padColorDiag.failed,padColorDiag.timeout,padColorDiag.denied);
    app("COLOR_EXT: id=%u hsic=%#x dither=%u igc=%u gamut=%u lut=(ok=%u fail=%u st=%#x) pa0=%#x dd0=%#x igc0=%#x gmt0=%#x\n",
        padColorDiag.colorId, padColorDiag.hsic, padColorDiag.dither, padColorDiag.igc, padColorDiag.gamut,
        padColorDiag.lutOk, padColorDiag.lutFail, padColorDiag.lutLastSt,
        rd(0x55800), rd(0x5582c), rd(0x56264), rd(0x56000));
    if (padColorDiag.matrices) {
        app("COLOR_MATRIX:");
        for (int64_t c : padColorDiag.last) app(" %lld",(long long)c);
        app("\n");
    }
    for (unsigned i=0; i<4; ++i) {
        const unsigned p=0x56700+i*0x2000, v=0x5000+i*0x2000;
        app("DSPP%u: pcc=%#x diag=%#x/%#x/%#x gc=%#x csc=%#x uv=%#x scale=%#x\n",i,
            rd(p),rd(p+0x10),rd(p+0x20),rd(p+0x30),rd(p+0xc0),rd(v+0x1a00),rd(v+0x18),rd(v+0xa04));
    }
    app("WB_WAIT: calls=%u elapsed_us=%llu yielded_us=%llu overlapping=%u latches=%u max_hold_us=%u\n",
        padWbTime.captures,static_cast<unsigned long long>(padWbTime.elapsed),
        static_cast<unsigned long long>(padWbTime.yielded),padWbTime.overlaps,
        padWbTime.latches,padWbTime.longestHeld);
    app("WRITEBACK: begin=%u done=%u failed=%u drain_fail=%u tap=%u irq=%#x pending=%#x fsr=%#x lines=%u/%u coverage=%u hash=%#x full=%#llx/%#llx dbg=(%u/%u %#x %#x %#x %#x %#x %#x)\n",
        padWbDiag.started,padWbDiag.complete,padWbDiag.failed,padWbDiag.drainFailed,padWbDiag.tap,
        padWbDiag.irq,padWbDiag.pending,padWbDiag.fsr,padWbDiag.lines[0],padWbDiag.lines[1],
        padWbDiag.coverage,padWbDiag.checksum,
        static_cast<unsigned long long>(padWbDiag.full[0]),static_cast<unsigned long long>(padWbDiag.full[1]),
        padWbDiag.dbg[0],padWbDiag.dbg[1],padWbDiag.dbg[2],padWbDiag.dbg[3],
        padWbDiag.dbg[4],padWbDiag.dbg[5],padWbDiag.dbg[6],padWbDiag.dbg[7]);
    const auto *ls = padDpuDiag.liveSnap;
    if (padSwapProbesEnabled()) app("SWAP_LIVE: trans=%u pend=%u act=%u famCur=%u famPend=%u pendVal=%u fence=%u fMs=%u timed=%u fl=%#x/%#x valCnt=%u exit=%u actBits=%#x fTgt=%u fRet=%u\n",
        ls[0], ls[1], ls[2], ls[3], ls[4], ls[5], ls[6], ls[7], ls[8], ls[9], ls[10], ls[11], ls[12], ls[13], ls[14], ls[15]);
    else app("SWAP_LIVE: exit=%u\n", ls[12]);
    if (padDpuDiag.clearCount) {
        const auto *cs = padDpuDiag.clearSnap;
        app("CLEAR_SNAP(%u): trans=%u pend=%u act=%u famCur=%u famPend=%u pendVal=%u fence=%u fMs=%u timed=%u fl=%#x/%#x valCnt=%u exit=%u actBits=%#x fTgt=%u fRet=%u\n",
            padDpuDiag.clearCount,
            cs[0], cs[1], cs[2], cs[3], cs[4], cs[5], cs[6], cs[7], cs[8], cs[9], cs[10], cs[11], cs[12], cs[13], cs[14], cs[15]);
    }
    if (padSwapProbesEnabled()) app("PIX: stride=%u len=%u y100=%#x y500=%#x y1059=%#x y1060=%#x y1500=%#x y2050=%#x x500y1500=%#x x2500y1500=%#x\n",
        padDpuDiag.pixMeta[2], padDpuDiag.pixMeta[3],
        padDpuDiag.pixels[0], padDpuDiag.pixels[1], padDpuDiag.pixels[2], padDpuDiag.pixels[3],
        padDpuDiag.pixels[4], padDpuDiag.pixels[5], padDpuDiag.pixels[6], padDpuDiag.pixels[7]);
    if (padDpuDiag.valid) {
        app("BOOT_CTL: L=(%#x,%#x,%#x,%#x) E=(%#x,%#x,%#x,%#x) E2=(%#x,%#x,%#x,%#x) E3=(%#x,%#x,%#x,%#x) top=%#x m3d=%#x dsc=%#x intf=%#x fp=%#x\n",
            padDpuDiag.ctl[0], padDpuDiag.ctl[1], padDpuDiag.ctl[2], padDpuDiag.ctl[3],
            padDpuDiag.ctl[6], padDpuDiag.ctl[7], padDpuDiag.ctl[8], padDpuDiag.ctl[9],
            padDpuDiag.ctl[10], padDpuDiag.ctl[11], padDpuDiag.ctl[12], padDpuDiag.ctl[13],
            padDpuDiag.ctl[14], padDpuDiag.ctl[15], padDpuDiag.ctl[16], padDpuDiag.ctl[17],
            padDpuDiag.ctl[4], padDpuDiag.ctl[20], padDpuDiag.ctl[21], padDpuDiag.ctl[22], padDpuDiag.ctl[23]);
        for (unsigned i = 0; i < 4; ++i) {
            const auto *v = padDpuDiag.vig[i];
            app("BOOT_VIG%u: sz=%#x sxy=%#x osz=%#x oxy=%#x adr=%#x str=%u fmt=%#x pat=%#x op=%#x pe=(%#x,%#x,%#x)\n",
                i, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11]);
        }
        for (unsigned i = 0; i < 4; ++i) {
            const auto *m = padDpuDiag.lm[i];
            app("BOOT_LM%u: op=%#x osz=%#x b0=%#x b1=%#x b3=(%#x,%#x) b4=(%#x,%#x)\n",
                i, m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7]);
        }
    }
    app("LIVE_CTL: L=(%#x,%#x,%#x,%#x) E=(%#x,%#x,%#x,%#x) E2=(%#x,%#x,%#x,%#x) E3=(%#x,%#x,%#x,%#x) E4=(%#x,%#x,%#x,%#x) fl=%#x fp=%#x intf=%#x dsc=%#x\n",
        rd(0x16000), rd(0x16004), rd(0x16008), rd(0x1600c),
        rd(0x16040), rd(0x16044), rd(0x16048), rd(0x1604c),
        rd(0x16070), rd(0x16074), rd(0x16078), rd(0x1607c),
        rd(0x160a0), rd(0x160a4), rd(0x160a8), rd(0x160ac),
        rd(0x160b8), rd(0x160bc), rd(0x160c0), rd(0x160c4),
        rd(0x16018), rd(0x160fc), rd(0x160f4), rd(0x160e8));
    // The Pineapple SSPP provides a worst-row value and an aggregate
    // over the selected vertical range. Read only when explicitly queried.
    unsigned mask=0, worst[4]={}, total[4]={};
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned p = 0x5000 + 0x2000 * i;
        const uint32_t ctrl=rd(p+0x44);
        if ((ctrl&(1u<<24)) && (rd(p+0x38)&1u)) {
            mask|=1u<<i;
            worst[i]=rd(p+0x80)&0xffff;
            total[i]=rd(p+0x84);
        }
        app("LIVE_VIG%u: sz=%#x sxy=%#x osz=%#x oxy=%#x adr=%#x src2=%#x str=%u/%u fmt=%#x pat=%#x op=%#x uctl=%#x fcfg=%#x uerr=%#x pe=(%#x,%#x) qop=%#x\n",
            i, rd(p), rd(p+8), rd(p+0xc), rd(p+0x10), rd(p+0x14), rd(p+0x1c), rd(p+0x24), rd(p+0x28), rd(p+0x30), rd(p+0x34), rd(p+0x38),
            ctrl, rd(p+0x48), rd(p+0x138), rd(p+0x100), rd(p+0x108), rd(p+0xa04));
    }
    app("UBWC_TRAFFIC: mask=%#x worst=%u/%u/%u/%u total=%u/%u/%u/%u\n",
        mask,worst[0],worst[1],worst[2],worst[3],total[0],total[1],total[2],total[3]);
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned d = 0x25000 + 0x2000 * i;
        app("LIVE_DMA%u: sz=%#x sxy=%#x osz=%#x oxy=%#x adr=%#x str=%u fmt=%#x pat=%#x op=%#x clk=%#x\n",
            i, rd(d), rd(d+8), rd(d+0xc), rd(d+0x10), rd(d+0x14), rd(d+0x24), rd(d+0x30), rd(d+0x34), rd(d+0x38), rd(d+0x330));
    }
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned m = 0x45000 + 0x1000 * i;
        app("LIVE_LM%u: op=%#x osz=%#x b0=%#x b1=%#x b3=(%#x,%#x) b4=(%#x,%#x)\n",
            i, rd(m), rd(m+4), rd(m+8), rd(m+0x10), rd(m+0x68), rd(m+0x6c), rd(m+0x80), rd(m+0x84));
    }
    for (unsigned i = 0; i < 2; ++i) {
        const unsigned itf = 0x36000 + 0x1000 * i;
        app("LIVE_INTF%u: en=%#x cfg=%#x hsync=%#x vper=%u fc=%u lc=%#x underrun=%u fetch=%u\n",
            i + 1, rd(itf), rd(itf+4), rd(itf+8), rd(itf+0xc), rd(itf+0xac), rd(itf+0xb0), rd(itf+0x268),rd(itf+0x170));
    }
    return 1;
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// OPD2404 Batch 2 display pacing & async swap retirement:
// 1) IOMobileFramebufferRelbufInfo (notification type 7) via native 26C5035r
//    IOMobileFramebufferLegacy::relbufinfo_notify_dispatch(swapID, t1, t2)
// 2) Calibrated 64-frame telescoping VBlank PeriodEstimator + TimedPresent
//    anti-2-frame-latchup pacing (adapted from ios-on-switch-lmao SwitchTimedPresent.h)
//    using the 26C5035r IOMFBSwapIORequest offsets (+1072 requested, +1080 accepted).

extern "C" IOReturn native_legacy_relbuf_notify(void *display, uint32_t swapID, uint64_t time1, uint64_t time2);
extern "C" uint64_t opd2404_display_pacing[12];
extern "C" int opd2404_timed_present_mode;
extern "C" int opd2404_relbuf_notify_mode;

namespace pad_timed_present {

struct Clock {
    uint64_t nowAbsolute, nowContinuous;
    uint64_t lastFrameEnd;
    uint64_t period;
    uint64_t horizon;
    uint64_t accepted;
    bool periodCalibrated;
};

enum class Decision {
    Due,
    Early,
    NeedsPhase,
    OrdinaryUnphased,
    LatchupBroken,
};

static constexpr uint64_t kMaxPhaseAgePeriods = 120;
static constexpr uint64_t kUncalibratedMaxPhaseAgePeriods = 16;
static constexpr unsigned kPeriodSpanFrames = 64;

struct PeriodEstimator {
    uint64_t spanStart;
    uint32_t spanCount;
    uint64_t measured;

    bool observe(uint64_t now, uint64_t last, uint64_t nominal)
    {
        if (!last || now <= last || !nominal) {
            spanStart = now;
            spanCount = 0;
            return false;
        }
        const uint64_t delta = now - last;
        if (delta < nominal - nominal / 8 || delta > nominal + nominal / 8) {
            spanStart = now;
            spanCount = 0;
            return false;
        }
        if (spanCount == 0) {
            spanStart = last;
            spanCount = 1;
            return false;
        }
        if (++spanCount < kPeriodSpanFrames)
            return false;
        const uint64_t spanAvg = (now - spanStart + spanCount / 2) / spanCount;
        measured = measured ? (measured * 3 + spanAvg + 2) / 4 : spanAvg;
        spanStart = now;
        spanCount = 0;
        return true;
    }
};

[[maybe_unused]] static inline Decision decide(uint64_t requestedContinuous, const Clock &c)
{
    if (!requestedContinuous || !c.period || c.nowContinuous < c.nowAbsolute)
        return Decision::Due;
    const uint64_t asleep = c.nowContinuous - c.nowAbsolute;
    if (requestedContinuous <= asleep)
        return Decision::Due;
    const uint64_t requested = requestedContinuous - asleep;
    if (requested <= c.nowAbsolute + c.period / 2 || requested - c.nowAbsolute > c.horizon)
        return Decision::Due;
    const uint64_t lastFrameEnd = c.lastFrameEnd > c.nowAbsolute ? c.nowAbsolute : c.lastFrameEnd;
    const uint64_t span = c.period + c.period / 16;
    const bool ordinary = c.accepted && requested <= c.accepted + span;
    const uint64_t maxAge = c.periodCalibrated ? kMaxPhaseAgePeriods : kUncalibratedMaxPhaseAgePeriods;
    const uint64_t elapsed = lastFrameEnd ? c.nowAbsolute - lastFrameEnd : 0;
    const uint64_t agePeriods = elapsed / c.period;
    if (!lastFrameEnd || agePeriods >= maxAge)
        return ordinary ? Decision::OrdinaryUnphased : Decision::NeedsPhase;
    uint64_t nextFrameEnd = lastFrameEnd + c.period;
    if (agePeriods > 0) {
        const uint64_t nearest = lastFrameEnd + ((elapsed + c.period / 2) / c.period) * c.period;
        const uint64_t dist = nearest > c.nowAbsolute ? nearest - c.nowAbsolute : c.nowAbsolute - nearest;
        const uint64_t uncertainty = agePeriods * (c.periodCalibrated ? (c.period / 4096) : (c.period / 512));
        if (dist <= uncertainty)
            return ordinary ? Decision::OrdinaryUnphased : Decision::NeedsPhase;
        nextFrameEnd = nearest > c.nowAbsolute ? nearest : nearest + c.period;
    }
    if (requested <= nextFrameEnd + c.period / 2)
        return Decision::Due;
    // Break Darwin 26/27 IOMFBDisplay 2-frame latch-up: when free_pages == 1,
    // WindowServer stamps F(k+2) - 0.125*P (nextFrameEnd + 0.875*P). Holding that
    // stamp keeps two pages occupied indefinitely; release it immediately while
    // still honoring explicit presentAtTime:/CAMetalDisplayLink targets >= nextFrameEnd + P.
    if (requested > nextFrameEnd + (c.period * 3) / 4 &&
        requested < nextFrameEnd + c.period - c.period / 16)
        return Decision::LatchupBroken;
    return Decision::Early;
}

} // namespace pad_timed_present

class NativeLegacyDisplay : public IOMobileFramebufferLegacy {
    OSDeclareDefaultStructors(NativeLegacyDisplay)
    IOMemoryMap *bootMapping=nullptr;
    void *shadow=nullptr;uint64_t shadowBytes=0;bool shadowValid=false;
    bool primary=false;
    bool logicalPM=false;
    bool transferred=false;
    // Every request the validator accepted and the family has not retired yet. A client may submit swap N+1 while swap N is still on the GPU
    // (int-131: swap 3 was validated during swap 2's GPU copy and one remembered pointer lost swap 2, which then never retired and left
    // every wait on it busy), so more than one can be pending.
    static constexpr unsigned kPadValidatedSlots = 32;
    const OriginalLegacySwapRequest *validated[kPadValidatedSlots];
    bool isValidated(const OriginalLegacySwapRequest *request) const {
        if(!request)return false;
        bool found=false;
        const IOInterruptState st=padValLock();
        for(unsigned i=0;i<kPadValidatedSlots;++i)if(validated[i]==request){found=true;break;}
        padValUnlock(st);
        return found;
    }
    uint64_t traceRequestIds[kPadValidatedSlots];
    uint64_t traceNextRequest=0;
    uint64_t traceId(const OriginalLegacySwapRequest *r) {uint64_t id=0;const IOInterruptState st=padValLock();for(unsigned i=0;i<32;++i)if(validated[i]==r){if(!traceRequestIds[i])traceRequestIds[i]=++traceNextRequest;id=traceRequestIds[i];break;}padValUnlock(st);return id;}
    uint64_t validatedAt[kPadValidatedSlots];   // no initializer: IOKit objects are allocated zeroed, and a member memset would push the constructor's call to the original C2 out of the binding check's window
    static uint64_t nowUs() {uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);return ns/1000;}
    // Mutated under padValLock. Readers of the count alone do not need to
    // disable interrupts or rescan slots. Slot contents still require the lock.
    unsigned padValidatedDepth=0;
    unsigned validatedCount() const {return __atomic_load_n(&padValidatedDepth,__ATOMIC_RELAXED);}
    uint64_t padValidatedTime(const OriginalLegacySwapRequest *request, unsigned *depth=nullptr) const {
        uint64_t accepted=0;
        const IOInterruptState st=padValLock();
        for (unsigned i=0;i<kPadValidatedSlots;++i)
            if (validated[i]==request) {accepted=validatedAt[i];break;}
        if (depth) *depth=validatedCount();
        padValUnlock(st);
        return accepted;
    }
    void stat(unsigned index) {native_legacy_swapstat[index]=native_legacy_swapstat[index]+1;}
    void note(unsigned event,int slot,const OriginalLegacySwapRequest *request) {
        if (!padSwapProbesEnabled()) return;
        if(&native_gpu_trace_enabled && native_gpu_trace_enabled()) {
            OSObject *surface=nullptr;
            if(request)memcpy(&surface,reinterpret_cast<const unsigned char *>(request)+kRequestSurfaces,sizeof(surface));
            IOMemoryDescriptor *memory=surface?native_legacy_surface_descriptor(surface):nullptr;
            uint64_t physical=0;
            // Validation precedes prepare(). Only a retained direct slot owns wired pages.
            for(const auto &wired:directSlots)if(wired.surface==surface && wired.memory==memory){physical=wired.physical;break;}
            gpuTraceEvent(GpuTraceDisplay,0,traceId(request),event,uint64_t(uintptr_t(request)),uint64_t(uintptr_t(surface)),physical,
                          slot,shownSlot,pendingSlot,validatedCount());
            if(surface && (event==1 || event==4))gpuTraceEvent(GpuTraceDisplaySurface,0,traceId(request),physical,native_legacy_surface_width(surface),
                native_legacy_surface_height(surface),native_legacy_surface_stride(surface),native_legacy_surface_format(surface),
                native_legacy_surface_allocation(surface),memory?memory->getLength():0);
        }
        if (!native_legacy_ring_cap) {
        __atomic_fetch_add(&opd2404_swap_history_skipped, 1, __ATOMIC_RELAXED);
        return;
    }
    uint32_t submitted=0,retired=0;uint32_t outstanding=0;
        if(&native_adreno_fences && native_adreno_fences(&submitted,&retired)){const int32_t d=int32_t(submitted-retired);outstanding=d>0?(d>255?255:uint32_t(d)):0;}
        const uint32_t n=native_legacy_ring_count;volatile uint64_t *at=native_legacy_ring[n&(native_legacy_ring_cap-1)];
        at[0]=nowUs();
        at[1]=uint64_t(event)<<56|uint64_t(slot+1)<<48|uint64_t(validatedCount()&255)<<40|uint64_t(outstanding)<<24|((uintptr_t(request)>>4)&0xffffff);
        native_legacy_ring_count=n+1;
    }
    // Microseconds since this request was validated, 0 when it is not tracked.
    uint64_t sinceValidated(const OriginalLegacySwapRequest *request) const {
        uint64_t age=0;const IOInterruptState st=padValLock();for(unsigned i=0;i<32;++i)if(validated[i]==request && validatedAt[i]){age=nowUs()-validatedAt[i];break;}padValUnlock(st);if(age)return age;
        return 0;
    }
    void noteFlipDelay(const OriginalLegacySwapRequest *request) {
        if (!padSwapProbesEnabled()) return;
        const uint64_t us=sinceValidated(request);
        if(!us)return;
        native_legacy_swapstat[14]=native_legacy_swapstat[14]+uint32_t(us);
        if(us>native_legacy_swapstat[13])native_legacy_swapstat[13]=uint32_t(us>0xffffffffull?0xffffffffull:us);
        if(us>100000) {
            stat(12);
            if(!native_legacy_snap_count && native_legacy_ring_cap) {
                const uint32_t n=native_legacy_ring_count;
                for(unsigned i=0;i<64;++i) {
                    const uint32_t from=n>=64?n-64+i:i;
                    const uint32_t mask=native_legacy_ring_cap-1;native_legacy_snap[i][0]=from<n?native_legacy_ring[from&mask][0]:0;native_legacy_snap[i][1]=from<n?native_legacy_ring[from&mask][1]:0;
                }
                native_legacy_snap_count=1;
            }
        }
    }
    const OriginalLegacySwapRequest *gpuRequest=nullptr;
    uint64_t gpuTraceRequest=0;
    uint64_t gpuLength=0;
    bool gpuBypass=false;
    // The swap of the frame the GPU client is copying already retired (boot-arg early-retire, default 1). Retiring the offered
    // swap releases the frame shown before it, whose copy has finished (transferred held this one back); the offered frame itself stays
    // in use until the next swap retires, so the compositor never writes a frame the GPU is still reading.
    bool gpuRetired=false;
    // How a half-float surface is encoded (boot-arg fb-half=2: values already sRGB-encoded), as the GPU client converts it.
    static uint32_t halfOfferFormat() {
        unsigned mode=1;PE_parse_boot_argn("fb-half",&mode,sizeof(mode));
        return mode==2?NGP_RGBA16F_ENCODED:NGP_RGBA16F_LINEAR;
    }
    // The refresh tick runs on the family's work loop, the loop of the command gate that registers and removes the vsync clients, so the
    // client queue (kLegacyVsyncClients) never changes while the sender walks it.
    IOTimerEventSource *vsyncTimer=nullptr;
    uint64_t vsyncInterval=0,vsyncNext=0;
    unsigned vsyncHz=0;
    bool vsyncArmed=false;
    // Parsed before the family can submit a swap. Never cache the panel mode,
    // negotiated refresh rate or any request-specific synchronization state.
    bool caiTransferEnabled=false, caiValidateEnabled=false, caiRetireEnabled=false, caiDetachEnabled=true;
    void caiReadSwapOptions() {
        unsigned transfer=0, validate=0, retire=0, cpu=0, detach=1;
        PE_parse_boot_argn("offline-legacy-transfer",&transfer,sizeof(transfer));
        PE_parse_boot_argn("offline-legacy-validate",&validate,sizeof(validate));
        PE_parse_boot_argn("offline-legacy-retire",&retire,sizeof(retire));
        PE_parse_boot_argn("offline-legacy-cpu-present",&cpu,sizeof(cpu));
        PE_parse_boot_argn("opd2404-dpu-detach",&detach,sizeof(detach));
        caiTransferEnabled=transfer==1;
        caiValidateEnabled=validate==1;
        caiRetireEnabled=retire==1 || cpu==1;
        caiDetachEnabled=detach!=0;
    }
    // Direct scanout state, used on the work loop only. DPU 9.2 inside the MDP block (0xae01000): VIG 0 and 1 at 0x4000 and 0x6000 (source
    // address 0 at +0x14, stride 0 at +0x24; VIG 1 takes the right half through its own source x), CTL 0 at 0x15000 (flush at +0x18, VIG 0
    // and 1 are bits 0 and 1). i562: a flush of the two pipes latched within 5.4 ms with no start (the panel refreshes by itself).
    struct DirectSlot {OSObject *surface;IOMemoryDescriptor *memory;uint32_t iova;uint64_t used,physical;};
    static constexpr unsigned kDirectSlots=8;
    DirectSlot directSlots[kDirectSlots]={};
    IOMemoryMap *mdpMap=nullptr;
    volatile uint32_t *mdp=nullptr;
    uint64_t *directPages=nullptr;
    IOTimerEventSource *latchTimer=nullptr;
    const OriginalLegacySwapRequest *latchRequest=nullptr;
    uint64_t latchStart=0,directClock=0,lastConfirmedLatchUs=0,obsValidatedUs=0;
    uint64_t pendingFlipSubmitUs=0,pendingContentHash=0,prevConfirmedHash=0;
    uint32_t pendingObs5FrameId=0,pendingFenceWaitUs=0,lastFenceWaitUs=0,obsContentGen=0;
    uint8_t pendingDigestFlags=0;
    bool hasPrevConfirmedHash=false;
    unsigned lastConfirmedHz=0;
    bool phase1=false;
    void obsPath(unsigned path) {
        if(phase1){Phase1Write update;obsSet(8,path);obsInc(25+path);}
    }
    void confirmObservedLatch(uint64_t now) {
        const unsigned rate=vsyncHz?vsyncHz:native_legacy_refresh_hz();
        const unsigned hz=rate<=240?rate:0;
        obsSet(15,hz);
        if(!lastConfirmedLatchUs)obsInc(31);
        else if(!hz || !lastConfirmedHz)obsInc(18);
        else if(hz!=lastConfirmedHz)obsInc(32);
        else if(now<=lastConfirmedLatchUs)obsInc(33);
        else if(!obsValidatedUs)obsInc(34);
        else if(obsValidatedUs>lastConfirmedLatchUs && obsValidatedUs-lastConfirmedLatchUs>=50000)
            obsInc(17); // No validated request for at least 50 ms between these confirmations.
        else {
            const uint64_t dt=now-lastConfirmedLatchUs, scaled=dt*hz;
            const unsigned bin=scaled<=1000000?0:scaled<=1500000?1:scaled<=2000000?2:
                scaled<=2500000?3:scaled<=3000000?4:scaled<=4000000?5:6;
            obsInc(19+bin);obsInc(10);obsInc(11,dt);
            if(dt>obsGet(12))obsSet(12,dt);
            if(bin>=2)obsInc(13);
            if(bin>=4)obsInc(14);
        }
        lastConfirmedLatchUs=now;lastConfirmedHz=hz;
    }
    int shownSlot=-1,pendingSlot=-1;
    uint32_t shownStride=0;
    // Keep the first successful fence snapshot for this request across pending and busy polls.
    const OriginalLegacySwapRequest *fenceFor=nullptr;
    uint32_t fenceTarget=0;
    uint64_t fenceSince=0;
    bool fenceCaptured=false,fenceSlow=false;
    const OriginalLegacySwapRequest *wbWaitFor=nullptr;
    uint64_t wbWaitSince=0;
    IOTimerEventSource *fenceTimer=nullptr;
    bool directOn=false,directBoot=true;
    static constexpr uint32_t kVig[2]={0x4000,0x6000},kCtlFlush=0x15018,kBootIova=0xb8000000U,kBootStride=0x2fa0;
// SPDX-License-Identifier: BSD-2-Clause-Patent
// One CTL0 owns the four firmware VIGs, each fetching a 750-pixel slice.
// Keep GOP's BGRX frame intact. A second frame in the same FDT reservation
// stores BGR without padding per pixel. Both retain eight bits per colour.
static constexpr uint32_t padBase = 0xd5100000, padTail = padBase + 0x1844000;
static constexpr unsigned padWidth = 3000, padHeight = 2120, padPitch = 9024;
static constexpr unsigned padPipeMask = (1u << 18) | 7;
static_assert(padTail - padBase >= 12000 * padHeight &&
              padTail - padBase + padPitch * padHeight <= 0x2b00000, "stock splash bounds");
static constexpr unsigned padChunkRows = 256, padChunks = (padHeight + padChunkRows - 1) / padChunkRows;
static_assert((padPitch * padChunkRows) % 16384 == 0, "native page-aligned scanout pieces");
IOMemoryMap *padDpuMap = nullptr, *padBacking[padChunks] = {};
uintptr_t padChunkBase[padChunks] = {};
IOTimerEventSource *padTimer = nullptr;
volatile uint32_t *padDpu = nullptr;
const OriginalLegacySwapRequest *padPending = nullptr;
const OriginalLegacySwapRequest *padActiveRequest = nullptr;
bool padCommitDirect = false;
unsigned padFrame[2] = {}, padFormat = 0, padPattern = 0;
uint64_t padStart = 0;
uint64_t padLastLatchUs = 0;
bool padTried = false, padQualified = false, padReady = false, padTailShown = false, padLate = false;
bool padCanceled = false;
unsigned padRecoveryStage = 0;
bool padBlanked = false;
bool padUseSlots = false, padNextTail = false;
bool padSlotUncached[8] = {};
IOMemoryDescriptor *padSlotCompMem[8] = {};
uint64_t padSlotIosPa0[8] = {};
uint64_t padSlotMid[8] = {}, padSlotLast[8] = {};
uint32_t padSlotPages[8] = {};
uint64_t padSlotMapping[8] = {};
IOMemoryMap *padShownView = nullptr, *padNextView = nullptr;
IOMemoryMap *padShownView1 = nullptr, *padNextView1 = nullptr;
int padShownSlot1 = -1, padPendingSlot1 = -1;
uint32_t padAllocating = 0;
uint32_t padReservedSlots = 0;
uint32_t padScanningSlots = 0, padArmedSlots = 0;
const OriginalLegacySwapRequest *padReservedFor = nullptr;
const OriginalLegacySwapRequest *padDeferredFence = nullptr;
int padExtraShown[2] = {-1,-1}, padExtraPending[2] = {-1,-1};
IOMemoryMap *padExtraView[2] = {}, *padExtraNext[2] = {};
unsigned padExtraStride[2] = {};
bool padSlotPinned(int k) const {
    if (k == shownSlot || k == pendingSlot || k == padShownSlot1 || k == padPendingSlot1) return true;
    for (unsigned j=0; j<2; ++j)
        if (k == padExtraShown[j] || k == padExtraPending[j]) return true;
    return ((padAllocating | padReservedSlots | padScanningSlots | padArmedSlots) & (1u << k)) != 0;
}
void padPublishScanoutKeys() {
    const uint32_t current=padScanningSlots|padArmedSlots|padReservedSlots;
    uint32_t added=current & ~__atomic_load_n(&padScanMask,__ATOMIC_RELAXED);
    while (added) {
        const unsigned i=__builtin_ctz(added);
        added&=added-1;
        auto &s=padScanKeys[i];
        if (__atomic_load_n(&s.mapping,__ATOMIC_RELAXED)==padSlotMapping[i]) continue;
        __atomic_store_n(&s.mapping,0,__ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        __atomic_store_n(&s.first,directSlots[i].physical,__ATOMIC_RELAXED);
        __atomic_store_n(&s.middle,padSlotMid[i],__ATOMIC_RELAXED);
        __atomic_store_n(&s.last,padSlotLast[i],__ATOMIC_RELAXED);
        __atomic_store_n(&s.iova,directSlots[i].iova,__ATOMIC_RELAXED);
        __atomic_store_n(&s.pages,padSlotPages[i],__ATOMIC_RELAXED);
        __atomic_store_n(&s.mapping,padSlotMapping[i],__ATOMIC_RELEASE);
    }
    __atomic_store_n(&padScanMask,current,__ATOMIC_RELEASE);
}
unsigned padNextStride = 0, padNextStride1 = 0;
unsigned padLastCounter[2]{};
bool padHaveDirectCounter = false;
enum PadMissStage : unsigned { BeforeFenceQuery, WaitingForFence, PreparingSurface, CleaningToProgram, MissingSample };
const OriginalLegacySwapRequest *padMeasuredSwap = nullptr;
PadMissStage padMissStage = MissingSample;
bool padSawReadyFence = false;
uint64_t padRetryAt = 0;
uint64_t padPendingIrqEdge = 0, padPendingIrqCont = 0;
uint32_t *padHalfRow = nullptr;
struct PadSourceView { IOMemoryDescriptor *descriptor; IOMemoryMap *view; uint64_t lastUse; bool preserveCache; };
PadSourceView padSources[16] = {};
uint64_t padUse = 0;
struct PadPackJob {
    const uint8_t *source;
    uint64_t stride;
    const uintptr_t *chunks;
};
PadPackJob padJob{};
thread_call_t padPackWorker = nullptr;
IOTimerEventSource *padVblankSource = nullptr;
IOInterruptEventSource *padVblankIrqSource = nullptr;
IOInterruptEventSource *padWbIrqSource = nullptr;
IOTimerEventSource *padTimedTimer = nullptr;
const OriginalLegacySwapRequest *padTimedRequest = nullptr;
IOInterruptEventSource *padFenceSource = nullptr;
IOCommandGate *padFenceGate = nullptr;
IOCommandGate *padHzGate = nullptr;
IOTimerEventSource *padAutoHzTimer = nullptr;
IOMemoryMap *padDsiHostMap[2] = {};
volatile uint32_t *padDsiHost[2] = {};
uint32_t padDsiSavedDb[2] = {};
unsigned padActivePanelHz = 120;
uint64_t padAutoLastSwapNs = 0, padAutoWinStartNs = 0;
uint32_t padAutoWinSwaps = 0, padAutoFastStreak = 0;
bool padInFenceAction = false;
uint64_t padLastNotify = 0, padLastHwNotify = 0;
uint64_t padLastLatchAbs = 0, padLastHwVblankAbs = 0;
cai_timing::LatchClock caiPhase{};
uint64_t caiReadyAt=0, caiQueryAt=0;
bool caiUsePanelTiming() const {
    // During a mode transition the client and the panel may still disagree.
    return padActivePanelHz == vsyncHz && cai_timing::highRefresh(padActivePanelHz);
}
uint64_t caiPanelPeriod() const {
    return caiUsePanelTiming() ?
        cai_timing::period(vsyncInterval,padPeriodEst.measured) : vsyncInterval;
}
pad_timed_present::PeriodEstimator padPeriodEst{};
uint32_t padVblankMisses = 0;
using PadScanGeom = pad_dpu::Geometry;
static constexpr unsigned kPadLayers = pad_dpu::maxLayers;
static bool padReadVideo(OSObject *,uint32_t,const PadScanGeom &,pad_dpu::Video &) {
        return false; // no validated plane offsets in 24A446
    }


void padProgramVideo(unsigned i, uint32_t addr, const pad_dpu::Video &v) {
    const unsigned p = padPipe(i);
    if (padVigWasUbwc) padClearPipeErrors(p,true,i);
    // SDE linear pseudoplanar, H2V2, Y/CbCr, 2 components. In P010 the
    // most significant ten bits reside in each 16-bit sample.
    const uint32_t fmt = (3u<<23) | (2u<<19) | (1u<<15) | (1u<<12) | (1u<<9) | 0x3fu |
                         (v.ten ? (1u<<14)|(1u<<18) : 1u<<17);
    padWrite(p+0x14, addr + v.yBase);
    padWrite(p+0x18, addr + v.uvBase);
    padWrite(p+0x1c, 0);
    padWrite(p+0x20, 0);
    padWrite(p+0x24, v.yPitch | (v.uvPitch << 16));
    padWrite(p+0x28, 0);
    padWrite(p+0x30, fmt);
    padWrite(p+0x34, 0x201u);
    padWrite(p+0x38, (padOpModeSaved[i] & ~1u) | (1u<<31));
    padWrite(p+0x44, 0);
    padWrite(p+0x48, padFetchCfgSaved[i]);
    const unsigned csc = p+0x1a04;
    const int16_t *c = pad_dpu::csc(v);
    for (unsigned j=0; j<9; j+=2) {
        uint32_t w = unsigned(c[j]) & 0x1fffu;
        if (j+1<9) w |= (unsigned(c[j+1]) & 0x1fffu) << 16;
        padWrite(csc + j*2, w);
    }
    for (unsigned j=0; j<3; ++j) {
        padWrite(csc+0x14+4*j, v.full ? 1023u : (64u<<16) | (j ? 960u : 940u));
        padWrite(csc+0x20+4*j, 1023u);
        padWrite(csc+0x2c+4*j, j ? 0xfe00u : v.full ? 0 : 0xffc0u);
        padWrite(csc+0x38+4*j, 0);
    }
    padWrite(p+0x1a00, 3u);
    const auto tr = static_cast<pad_dpu::Transfer>(v.transfer);
    const uint32_t ucsc = pad_dpu::ucscOpMode(tr, pad_dpu::Transfer::Sdr);
    padWrite(p+0x700u, ucsc);
    padWrite(p+0x200u, 0u);
    opd2404_dpu_setup_pipe_qos(i, false, true, true, true);
}

static constexpr PadScanGeom padFullGeom{0, 0, padWidth, padHeight, 0, 0, padWidth, padHeight};
static constexpr unsigned padDmaPipeMask = (1u << 11) | (1u << 12) | (1u << 24) | (1u << 25);
struct PadSwapLayer {
    bool active;
    bool updated;
    bool scaled;
    uint8_t flip; // BIT(0)=FLIP_LR, BIT(1)=FLIP_UD
    OSObject *surface;
    PadScanGeom geom;
    pad_dpu::Video video;
};
struct PadSwapPlan {
    PadSwapLayer layers[kPadLayers];
    uint32_t activeMask;
    uint32_t background;
    bool singleFull;
    bool blank;
};
uint32_t padCtlLayerSaved[4] = {};
uint32_t padQseedOpSaved[4] = {};
uint32_t padOpModeSaved[4] = {};
uint32_t padFetchCfgSaved[4] = {};
uint32_t padQseedVersion = 0;
uint32_t padVig1OutXy = 0;
bool padDmaInited = false;
bool padDmaWasActive = false;
bool padVigWasOnTop = false;
bool padCustomMode = false;
bool padVigWasUbwc = false;
bool padDmaWasUbwc = false;
bool padCurUbwc = false;
bool padNextUbwc = false;
using PadUbwcScanInfo = pad_dpu::Ubwc;
bool padLayoutLatched=false, padLayoutQueued=false;
uint32_t padRegWrites=0;
PadUbwcScanInfo padCurUbwcInfo[kPadLayers] = {};
PadUbwcScanInfo padNextUbwcInfo[kPadLayers] = {};
PadUbwcScanInfo padSlotUbwc[8] = {};
bool padCurActive[kPadLayers] = {};
bool padNextActive[kPadLayers] = {};
PadScanGeom padCurGeom[kPadLayers] = {padFullGeom, padFullGeom};
PadScanGeom padNextGeom[kPadLayers] = {padFullGeom, padFullGeom};
unsigned padCurStride[kPadLayers] = {};
bool padValActive[kPadLayers] = {};
bool padValScaled[kPadLayers] = {};
PadScanGeom padValGeom[kPadLayers] = {};
    bool padVigWasExtFmt = false;
    uint32_t padPipeCpMask = 0u; // bits 0..3 = VIG0..3, 4..9 = DMA0..5 with non-zero UCSC/FP16
    uint32_t padCurFormat[kPadLayers] = {}, padNextFormat[kPadLayers] = {};
    uint8_t padCurTransfer[kPadLayers] = {}, padNextTransfer[kPadLayers] = {};
    uint8_t padCurFlip[kPadLayers] = {}, padNextFlip[kPadLayers] = {}, padValFlip[kPadLayers] = {};
    uint32_t padCurBg = 0u, padNextBg = 0u, padAppliedBg = 0u, padDimArgb = 0u;
    bool padDma45Inited = false;
    uint32_t padUsedPipeMask = 0xfu, padUsedMrMask = 0u;
    pad_dpu::rm::Plan padCurPlan{};
    pad_dpu::Video padCurVideo[kPadLayers] = {}, padNextVideo[kPadLayers] = {}, padValVideo[kPadLayers] = {};
uint32_t padCscMask = 0;
void padDropExtraLayers() {
    padLayoutQueued=padLayoutLatched=false;
    for (unsigned l=2; l<kPadLayers; ++l) {
        unsigned j=l-2;
        OSSafeReleaseNULL(padExtraView[j]);
        OSSafeReleaseNULL(padExtraNext[j]);
        padExtraShown[j] = padExtraPending[j] = -1;
        padCurActive[l] = padNextActive[l] = padValActive[l] = false;
        padCurVideo[l] = padNextVideo[l] = padValVideo[l] = {};
        padCurFormat[l] = padNextFormat[l] = 0u;
        padCurTransfer[l] = padNextTransfer[l] = 0u;
        padCurFlip[l] = padNextFlip[l] = padValFlip[l] = 0u;
    }
    padAllocating = 0;
}
static void padBuildRmCaps(const bool *active, const PadScanGeom *geom, const pad_dpu::Video *video,
                           const PadUbwcScanInfo *ubwc, const uint32_t *fmt, const uint8_t *tr,
                           const uint8_t *flip, pad_dpu::rm::LayerCaps (&caps)[kPadLayers]) {
    for (unsigned l = 0; l < kPadLayers; ++l) {
        if (!active[l] || geom[l].scaled() || video[l].enabled()) { caps[l] = {false}; continue; }
        const bool isUbwc = ubwc && ubwc[l].active;
        const bool isFp16 = fmt && fmt[l] == 0x52476841u;
        const bool hasTr = tr && tr[l] != 0u;
        const bool hasFlip = flip && (flip[l] & 3u) != 0u;
        caps[l] = {!isUbwc && !isFp16 && !hasTr && !hasFlip};
    }
}
bool padPlanRoute(PadSwapPlan &plan) const {
    bool active[kPadLayers]{};
    PadScanGeom geoms[kPadLayers]{};
    pad_dpu::Video video[kPadLayers]{};
    uint8_t flips[kPadLayers]{};
    for (unsigned l=0; l<kPadLayers; ++l) {
        active[l] = plan.layers[l].active;
        geoms[l] = plan.layers[l].geom;
        video[l] = plan.layers[l].video;
        flips[l] = plan.layers[l].flip;
    }
    pad_dpu::rm::LayerCaps caps[kPadLayers]{};
    padBuildRmCaps(active, geoms, video, nullptr, nullptr, nullptr, flips, caps);
    pad_dpu::rm::Plan rp{};
    if (!pad_dpu::rm::allocate(active, geoms, video, caps, !opd2404_dpu_rm_dp_active(),
                               padVig1OutXy == 750u, rp)) {
        padDpuCount(padDpuPerf.noRoute);
        return false;
    }
    plan.activeMask = rp.activeMask;
    plan.blank = !plan.activeMask;
    plan.singleFull = rp.activeMask == 1 && plan.layers[0].updated &&
                      !video[0].enabled() && geoms[0] == padFullGeom && flips[0] == 0u;
    return true;
}
void padRememberValidated(const PadSwapPlan &plan) {
    for (unsigned l=0; l<kPadLayers; ++l) {
        padValActive[l] = plan.layers[l].active;
        padValScaled[l] = padValActive[l] && plan.layers[l].scaled;
        padValGeom[l] = plan.layers[l].geom;
        padValVideo[l] = plan.layers[l].video;
        padValFlip[l] = plan.layers[l].flip;
    }
}
uint32_t padLastFlushMask = padPipeMask;
uint32_t padShadowFlushMask = 0;
// Keep the IOKit object below KALLOC_SAFE_ALLOC_SIZE. The array
// outlives all swap cancellations and is released only by free().
PadSwapPlan *padValidatedPlans = nullptr;
bool padPreparePlans() {
    if (!padValidatedPlans)
        padValidatedPlans = static_cast<PadSwapPlan *>(IOMallocZero(sizeof(PadSwapPlan)*kPadValidatedSlots));
    return padValidatedPlans && padEnsureValLock() && padPrepareColor();
}
__attribute__((minsize)) void padFreePlans() {
    if (padColor) IOFree(padColor, sizeof(PadColor));
    padColor = nullptr;
    if (padValidatedPlans) IOFree(padValidatedPlans, sizeof(PadSwapPlan)*kPadValidatedSlots);
    padValidatedPlans = nullptr;
}
bool padValidatedPlanValid[kPadValidatedSlots] = {};

static IOSimpleLock *padEnsureValLock() {
    static IOSimpleLock *lockPtr = nullptr;
    IOSimpleLock *l = __atomic_load_n(&lockPtr, __ATOMIC_ACQUIRE);
    if (l) return l;
    IOSimpleLock *fresh = IOSimpleLockAlloc();
    if (!fresh) return nullptr;
    IOSimpleLock *expected = nullptr;
    if (!__atomic_compare_exchange_n(&lockPtr, &expected, fresh, false, __ATOMIC_RELEASE, __ATOMIC_ACQUIRE)) {
        IOSimpleLockFree(fresh);
        return expected;
    }
    return fresh;
}
IOInterruptState padValLock() const {
    IOSimpleLock *l = padEnsureValLock();
    return l ? IOSimpleLockLockDisableInterrupt(l) : 0;
}
void padValUnlock(IOInterruptState st) const {
    IOSimpleLock *l = padEnsureValLock();
    if (l) IOSimpleLockUnlockEnableInterrupt(l, st);
}
bool padIsLiveSwap(const OriginalLegacySwapRequest *r) const {
    if (!r) return false;
    return r == padPending || r == padActiveRequest || r == padTimedRequest ||
           r == fenceFor || r == wbWaitFor || r == gpuRequest || r == latchRequest ||
           r == pendingSwapRequest() || r == padFamilyCurrent();
}
// Walk IOMobileFramebufferLegacy's live pending tailq (24A446 head and next from the generated ABI).
// Call only while holding the display workloop gate.
bool padIsQueuedSwap(const OriginalLegacySwapRequest *r) const {
    if (!r) return false;
    const OriginalLegacySwapRequest *node = pendingSwapRequest();
    for (unsigned hops = 0; node && hops < 64; ++hops) {
        if (node == r) return true;
        const OriginalLegacySwapRequest *next = nullptr;
        memcpy(&next, reinterpret_cast<const unsigned char *>(node) + kRequestNext, sizeof(next));
        node = next;
    }
    return false;
}
// Publish the request and its optional plan together. A repeated validation
// can replace a layered plan with a blank request lacking a plan.
unsigned addValidated(const OriginalLegacySwapRequest *request, const PadSwapPlan *plan,
                      bool *wasEmpty=nullptr) {
    if (!request) return validatedCount();
    const IOInterruptState st=padValLock();
    unsigned depth=validatedCount();
    if (wasEmpty) *wasEmpty=!depth;
    unsigned slot=depth ? kPadValidatedSlots : 0;
    for (unsigned i=0;depth && i<kPadValidatedSlots;++i) {
        if (validated[i]==request) {slot=i;break;}
        if (!validated[i] && slot==kPadValidatedSlots) slot=i;
    }
    if (slot==kPadValidatedSlots) slot=padPickValidatedEvictSlotLocked();
    const auto *previous=validated[slot];
    if (previous!=request) traceRequestIds[slot]=0;
    validated[slot]=request;
    validatedAt[slot]=nowUs();
    padValidatedPlanValid[slot]=plan && padValidatedPlans;
    if (padValidatedPlanValid[slot]) padValidatedPlans[slot]=*plan;
    if (!previous) __atomic_store_n(&padValidatedDepth,++depth,__ATOMIC_RELAXED);
    padValUnlock(st);
    if (previous && previous!=request) padForgetSwapFence(previous);
    return depth;
}
bool padCopyValidatedPlan(const OriginalLegacySwapRequest *request, PadSwapPlan *out,
                          uint64_t *acceptedUs=nullptr) const {
    if (!out) return false;
    bool found = false;
    const IOInterruptState st = padValLock();
    for (unsigned i = 0; i < kPadValidatedSlots; ++i) {
        if (validated[i] == request && padValidatedPlanValid[i]) {
            *out = padValidatedPlans[i];
            if (acceptedUs) *acceptedUs=validatedAt[i];
            found = true;
            break;
        }
    }
    padValUnlock(st);
    return found;
}
void padClearValidatedSlotLocked(unsigned i) {
    padValidatedPlanValid[i]=false;
    validated[i]=nullptr;
    validatedAt[i]=0;
    traceRequestIds[i]=0;
}
void removeValidated(const OriginalLegacySwapRequest *request) {
    if (!request) return;
    const IOInterruptState st=padValLock();
    for (unsigned i=0;i<kPadValidatedSlots;++i) {
        if (validated[i]!=request) continue;
        padClearValidatedSlotLocked(i);
        __atomic_store_n(&padValidatedDepth,validatedCount()-1u,__ATOMIC_RELAXED);
        break;
    }
    padValUnlock(st);
    padForgetSwapFence(request);
}
unsigned padClearValidatedPlans() {
    padDeferredFence=nullptr;
    padReleaseReservations();
    const IOInterruptState st = padValLock();
    const unsigned depth=validatedCount();
    for (unsigned i=0;i<kPadValidatedSlots;++i) padClearValidatedSlotLocked(i);
    __atomic_store_n(&padValidatedDepth,0u,__ATOMIC_RELAXED);
    padValUnlock(st);
    return depth;
}
// Safe workloop-gated cleanup for requests dropped by IOMFB without retiring.
// Never uses FIFO timestamp order because IOMFB inserts priority/cursor swaps at queue head.
void padPruneStaleValidated() {
    const uint64_t now = nowUs();
    const OriginalLegacySwapRequest *toForget[kPadValidatedSlots];
    unsigned forgetCnt = 0;
    const IOInterruptState st = padValLock();
    for (unsigned i = 0; i < kPadValidatedSlots; ++i) {
        const OriginalLegacySwapRequest *r = validated[i];
        if (!r || !validatedAt[i] || now <= validatedAt[i] + 20000ULL) continue;
        if (padIsLiveSwap(r) || padIsQueuedSwap(r)) continue;
        toForget[forgetCnt++] = r;
        padClearValidatedSlotLocked(i);
    }
    if (forgetCnt) __atomic_store_n(&padValidatedDepth,validatedCount()-forgetCnt,__ATOMIC_RELAXED);
    padValUnlock(st);
    for (unsigned i = 0; i < forgetCnt; ++i) padForgetSwapFence(toForget[i]);
}
unsigned padPickValidatedEvictSlotLocked() const {
    unsigned best = 0;
    uint64_t bestAt = UINT64_MAX;
    for (unsigned i = 0; i < kPadValidatedSlots; ++i) {
        if (!validated[i]) return i;
        if (padIsLiveSwap(validated[i])) continue;
        if (validatedAt[i] < bestAt) {
            bestAt = validatedAt[i];
            best = i;
        }
    }
    return best;
}
PadSwapPlan padResolvePlanForKick(const PadSwapPlan &stored) const {
    PadSwapPlan plan = stored;
    for (unsigned l = 0; l < kPadLayers; ++l) {
        if (!plan.layers[l].updated) {
            plan.layers[l].active = padCurActive[l];
            plan.layers[l].geom = padCurGeom[l];
            plan.layers[l].video = padCurVideo[l];
            plan.layers[l].flip = padCurFlip[l];
            plan.layers[l].scaled = padCurActive[l] && padGeomScaled(padCurGeom[l]);
        }
    }
    if (!padPlanRoute(plan)) {
        // The speculative predecessor may have been cancelled. Recheck
        // under the gate and refuse rather than using stale pipe choices.
        plan.singleFull = false;
        plan.blank = false;
    }
    return plan;
}

static bool padGeomScaled(const PadScanGeom &g) {
    return g.sw != g.dw || g.sh != g.dh;
}

void padSyncValidatedState() {
    for (unsigned l = 0; l < kPadLayers; ++l) {
        padValActive[l] = padCurActive[l];
        padValGeom[l] = padCurGeom[l];
        padValVideo[l] = padCurVideo[l];
        padValScaled[l] = padCurActive[l] && padGeomScaled(padCurGeom[l]);
    }
}

bool padDetachEnabled() const {return caiDetachEnabled;}

bool padExtractSwap(const OriginalLegacySwapRequest *request, uint32_t dispW, uint32_t dispH,
                           const bool prevActive[kPadLayers], const bool prevScaled[kPadLayers],
                           PadSwapPlan *outPlan, unsigned *outReason) {
    PadSwapPlan plan{};
    auto bytes = reinterpret_cast<const unsigned char *>(request);
    auto word = [&](unsigned offset) { uint32_t v = 0; memcpy(&v, bytes + offset, 4); return v; };
    OSObject *surfaces[4] = {};
    memcpy(surfaces, bytes + kRequestSurfaces, sizeof(surfaces));
    const uint32_t updated = word(kRequestMasks);
    // Note: kRequestMasks+4 is IOMFB's layers_completed/ready mask (set immediately for
    // disabled/null layers and ORed with (1<<l) by swap_submit_gated/swap_signal when each
    // surface's GPU render completes). Always use surfaces[l] == nullptr to detect a disabled layer.
    const uint32_t completed = word(kRequestMasks + 4);
    const uint32_t background = word(kRequestMasks + 8);
    const uint32_t known = 0x8000000fU;
    if (((updated | completed) & ~known) || (completed & ~updated)) {
        if (outReason) *outReason = 2;
        return false;
    }
    const bool detach = padDetachEnabled();
    if (!detach && (surfaces[2] || surfaces[3])) {
        if (outReason) *outReason = 2;
        return false;
    }
    plan.background = background;
    bool optionsOk = true;
    for (unsigned offset = kRequestOptions; offset <= kRequestOptions + 8; offset += 4)
        optionsOk = optionsOk && word(offset) == 0;
    if (!dispW || !dispH || !optionsOk || word(kRequestDims) != dispW || word(kRequestDims + 4) != dispH) {
        if (outReason) *outReason = 3;
        return false;
    }
    for (unsigned l = 0; l < kPadLayers; ++l) {
        const bool upd = ((updated >> l) & 1U) != 0;
        if (!upd) {
            plan.layers[l].active = prevActive[l];
            plan.layers[l].updated = false;
            plan.layers[l].scaled = prevActive[l] && prevScaled[l];
            plan.layers[l].geom = prevActive == padCurActive ? padCurGeom[l] : padValGeom[l];
            plan.layers[l].video = prevActive == padCurActive ? padCurVideo[l] : padValVideo[l];
            plan.layers[l].flip = prevActive == padCurActive ? padCurFlip[l] : padValFlip[l];
            continue;
        }
        plan.layers[l].updated = true;
        OSObject *surf = surfaces[l];
        if (!surf) {
            plan.layers[l].active = false;
            plan.layers[l].scaled = false;
            continue;
        }
        if (!surf->metaCast("IOSurface")) {
            if (outReason) *outReason = 2;
            return false;
        }
        if (l && !detach) {
            if (outReason) *outReason = 2;
            return false;
        }
        const uint32_t layerFlags = word(0x268u + l * 4u);
        if (layerFlags & 4U) {
            if (outReason) *outReason = 3;
            return false;
        }
        uint32_t srect[4] = {}, drect[4] = {};
        memcpy(srect, bytes + kRequestRect0 + l * 16u, sizeof(srect));
        memcpy(drect, bytes + kRequestRect1 + l * 16u, sizeof(drect));
        const PadScanGeom g{srect[0], srect[1], srect[2], srect[3], drect[0], drect[1], drect[2], drect[3]};
        const bool isFull = (g.sx == 0 && g.sy == 0 && g.sw == dispW && g.sh == dispH &&
                             g.dx == 0 && g.dy == 0 && g.dw == dispW && g.dh == dispH);
        if (!isFull) {
            if (!detach || !g.sw || !g.sh || !g.dw || !g.dh) {
                if (outReason) *outReason = 3;
                return false;
            }
            if (g.dx > dispW || g.dw > dispW - g.dx || g.dy > dispH || g.dh > dispH - g.dy) {
                if (outReason) *outReason = 3;
                return false;
            }
            if (g.sx > 16384u || g.sy > 16384u || g.sw > 16384u - g.sx || g.sh > 16384u - g.sy ||
                g.dw > g.sw * 4u || g.sw > g.dw * 4u || g.dh > g.sh * 4u || g.sh > g.dh * 4u) {
                if (outReason) *outReason = 3;
                return false;
            }
        }
        plan.layers[l].active = true;
        plan.layers[l].surface = surf;
        plan.layers[l].geom = g;
        plan.layers[l].scaled = padGeomScaled(g);
        plan.layers[l].flip = static_cast<uint8_t>(layerFlags & 3U);
        if (plan.layers[l].scaled && plan.layers[l].flip) {
            if (outReason) *outReason = 3;
            return false;
        }
        const uint32_t fmt = native_legacy_surface_format(surf);
        if (pad_dpu::videoFormat(fmt) && (!detach || !padReadVideo(surf, fmt, g, plan.layers[l].video))) {
            if (outReason) *outReason = 4;
            return false;
        }
    }
    if (!padPlanRoute(plan) || (plan.blank && !(updated & known))) {
        if (outReason) *outReason = 3;
        return false;
    }
    if (outPlan) *outPlan = plan;
    if (outReason) *outReason = 0;
    return true;
}

static void padRecordRejectedSwap(const OriginalLegacySwapRequest *request, unsigned reason) {
    __atomic_fetch_add(&opd2404_dpu_detach_stats[3], 1u, __ATOMIC_RELAXED);
    if (!request) return;
    auto bytes = reinterpret_cast<const unsigned char *>(request);
    auto word = [&](unsigned offset) { uint32_t v = 0; memcpy(&v, bytes + offset, 4); return v; };
    OSObject *surfaces[4] = {};
    memcpy(surfaces, bytes + kRequestSurfaces, sizeof(surfaces));
    uint32_t lmask = 0;
    for (unsigned i = 0; i < 4; ++i) if (surfaces[i]) lmask |= (1u << i);
    opd2404_dpu_detach_stats[4] = reason;
    opd2404_dpu_detach_stats[5] = word(kRequestMasks);
    opd2404_dpu_detach_stats[6] = word(kRequestMasks + 4);
    opd2404_dpu_detach_stats[7] = word(kRequestMasks + 8);
    opd2404_dpu_detach_stats[8] = word(kRequestOptions);
    opd2404_dpu_detach_stats[9] = word(kRequestOptions + 4);
    opd2404_dpu_detach_stats[10] = word(kRequestOptions + 8);
    opd2404_dpu_detach_stats[11] = lmask | ((word(0x268) & 0xfu) << 8) | ((word(0x26c) & 0xfu) << 12);
}

static void padTimedFired(OSObject *owner, IOTimerEventSource *) {
    auto *self = static_cast<NativeLegacyDisplay *>(owner);
    if (!self->padTimedRequest) return;
    self->padTimedRequest = nullptr;
    self->kickSwapQueue();
}

void padCancelTimedPresent() {
    padTimedRequest = nullptr;
    if (padTimedTimer) padTimedTimer->cancelTimeout();
}

uint64_t padEffectivePeriod() const {
    return vsyncInterval;
}

void padObserveVblankPeriod(uint64_t edge) {
    const uint64_t nom = padEffectivePeriod();
    if (nom) {
        __atomic_store_n(&opd2404_display_pacing[9], nom, __ATOMIC_RELAXED);
        if (padPeriodEst.observe(edge, padLastHwVblankAbs, nom)) {
            __atomic_store_n(&opd2404_display_pacing[8], padPeriodEst.measured, __ATOMIC_RELAXED);
        }
    }
    padLastHwVblankAbs = edge;
}

uint64_t padSwapCompletionTime() {
    const uint64_t now = mach_absolute_time();
    uint64_t ts = padLastLatchAbs;
    const uint64_t maxAge = padEffectivePeriod() * 2ULL;
    if (!ts || ts > now || (maxAge && now - ts > maxAge)) ts = now;

    return ts;
}

void padNotifyRelbuf(uint32_t swapID, uint64_t shownAt = 0) {
    if (!swapID || __atomic_load_n(&opd2404_relbuf_notify_mode, __ATOMIC_RELAXED) == 0) return;
    void *relbufHead = nullptr;
    memcpy(&relbufHead, reinterpret_cast<const unsigned char *>(this) + 0x2098, sizeof(relbufHead));
    if (!relbufHead) {
        __atomic_fetch_add(&opd2404_display_pacing[1], 1ULL, __ATOMIC_RELAXED);
        return;
    }
    if (!shownAt) shownAt = padLastLatchAbs ? padLastLatchAbs : mach_absolute_time();
    const IOReturn rrc = native_legacy_relbuf_notify(this, swapID, shownAt, shownAt);
    if (rrc == kIOReturnSuccess)
        __atomic_fetch_add(&opd2404_display_pacing[0], 1ULL, __ATOMIC_RELAXED);
    else
        __atomic_fetch_add(&opd2404_display_pacing[2], 1ULL, __ATOMIC_RELAXED);
}

static bool padSwapHistoryRequested() {
    unsigned diagnostic = 0, gpuTrace = 0, exportSeconds = 0;
    PE_parse_boot_argn("diag", &diagnostic, sizeof(diagnostic));
    PE_parse_boot_argn("gpu-trace", &gpuTrace, sizeof(gpuTrace));
    PE_parse_boot_argn("diag-export", &exportSeconds, sizeof(exportSeconds));
    return diagnostic == 1 || gpuTrace == 1 || exportSeconds != 0;
}

void padArmVblank() {
    if (!padVblankSource) return;
    const auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    if (padVblank.source == padVblankSource && !padVblank.failed)
        padSetVblankLocked(!padBlanked && (padPending || padTimedRequest != nullptr || (vsyncTimer && vsyncWanted())));
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
}
void caiSendVblank(uint64_t edge,uint64_t continuous) {
    const uint64_t period=caiPanelPeriod();
    const bool live=vsyncTimer && !padBlanked && vsyncWanted() &&
        cai_timing::current(mach_absolute_time(),edge,period);
    if (live && edge>padLastHwNotify) padLastHwNotify=edge;
    if (live && cai_timing::fresh(edge,padLastNotify,period)) {
        cai_timing::note(cai_timing::Hardware);
        padLastNotify = edge;
        native_legacy_vsync_notify(this, edge, continuous, period);
        native_legacy_vsync_observed(1, padActivePanelHz ? padActivePanelHz : vsyncHz);
        ++opd2404_vblank_stats[3];
    }
}
void padHandleVblankWork(uint64_t edge, uint64_t continuous) {
    padVblankMisses = 0;
    if (edge>padLastHwVblankAbs) padObserveVblankPeriod(edge);
    padLatch(edge,continuous);
    if (padTimedRequest) {
        padTimedRequest = nullptr;
        if (padTimedTimer) padTimedTimer->cancelTimeout();
        kickSwapQueue();
    }
    caiSendVblank(edge,continuous);
    padArmVblank();
}
static void padVblankIrqFired(OSObject *owner, IOInterruptEventSource *sender, int) {
    auto *self = static_cast<NativeLegacyDisplay *>(owner);
    ++opd2404_vblank_stats[2];
    const auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    const bool valid = padVblank.irqSource == sender && padVblank.active && !padVblank.failed;
    const uint64_t edge = padVblank.absolute, continuous = padVblank.continuous;
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
    if (!valid) return;
    self->padHandleVblankWork(edge, continuous);
}
static void padWbIrqFired(OSObject *owner, IOInterruptEventSource *, int) {
    auto *self = static_cast<NativeLegacyDisplay *>(owner);
    if (self->padHzGate && self->padWbYield) {
        __atomic_fetch_add(&padIrqDiag.wbWake, 1u, __ATOMIC_RELAXED);
        self->padHzGate->commandWakeup(&self->padWbYield);
    }
}
static void padVblankFired(OSObject *owner, IOTimerEventSource *sender) {
    auto *self = static_cast<NativeLegacyDisplay *>(owner);
    ++opd2404_vblank_stats[2];
    const auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    const bool valid = padVblank.source == sender && padVblank.active && !padVblank.failed;
    const uint64_t edge = padVblank.absolute, continuous = padVblank.continuous;
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
    if (!valid) return;
    self->padHandleVblankWork(edge, continuous);
}
__attribute__((minsize)) void padInitVblank(IOWorkLoop *loop) {
    unsigned enabled = 0;
    if (!PE_get_default("opd2404-dpu-vblank", &enabled, sizeof(enabled)) || enabled != 1 ||
        opd2404_panel_mode[1] != 120 || !padUseSlots) return;
    opd2404_vblank_stats[0] = 1;
    // Acquire only an idle MDSS summary and an unclaimed INTF1 enable bit.
    if (padRead(0x10) || (padRead(0x1010) & padLeftVblank)) return;
    if (!__atomic_load_n(&padVblank.lock, __ATOMIC_ACQUIRE)) {
        auto *lock = IOSimpleLockAlloc();
        if (!lock) return;
        IOSimpleLock *empty = nullptr;
        if (!__atomic_compare_exchange_n(&padVblank.lock, &empty, lock, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED))
            IOSimpleLockFree(lock);
    }
    auto *source = IOTimerEventSource::timerEventSource(this, &NativeLegacyDisplay::padVblankFired);
    if (!source) return;
    if (loop->addEventSource(source) != kIOReturnSuccess) { source->release(); return; }
    source->enable();
    auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    if (padVblank.source || padVblank.failed) {
        IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
        loop->removeEventSource(source); source->release(); return;
    }
    padVblank.source = padVblankSource = source;
    padVblank.regs = padDpu;
    padVblank.registerMap = padDpuMap;
    const bool registered = padVblank.registered;
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
    if (auto *vsIrq = IOInterruptEventSource::interruptEventSource(this, &NativeLegacyDisplay::padVblankIrqFired)) {
        if (loop->addEventSource(vsIrq) == kIOReturnSuccess) {
            if (loop->getThread()) {
                vsIrq->enable();
                state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
                padVblank.irqSource = padVblankIrqSource = vsIrq;
                IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
            } else {
                loop->removeEventSource(vsIrq);
            }
        }
        if (!padVblankIrqSource) vsIrq->release();
    }
    if (auto *wbIrq = IOInterruptEventSource::interruptEventSource(this, &NativeLegacyDisplay::padWbIrqFired)) {
        if (loop->addEventSource(wbIrq) == kIOReturnSuccess) {
            if (loop->getThread()) {
                wbIrq->enable();
                state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
                padVblank.wbIrqSource = padWbIrqSource = wbIrq;
                IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
            } else {
                loop->removeEventSource(wbIrq);
            }
        }
        if (!padWbIrqSource) wbIrq->release();
    }
    uint32_t readback = 0;
    if (!registered) {
        const IOReturn result = armcpu_spi_attach(padDisplayIntid, false, padDisplayIrq, nullptr, &readback, nullptr);
        if (result != kIOReturnSuccess) { padStopVblank(); return; }
        state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
        padVblank.registered = true;
        if ((readback & 7) != 3) padVblank.failed = true;
        IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
    }
    state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    const bool usable = !padVblank.failed && (!registered || !armcpu_spi_mask(padDisplayIntid, false));
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
    if (!usable) { padStopVblank(); return; }
    if (PAD_DPU_FENCE_GATE) {
        auto *gate = IOCommandGate::commandGate(this, &NativeLegacyDisplay::padRetiredFence);
        if (gate && loop->addEventSource(gate) == kIOReturnSuccess) {
            // IOEventSource keeps a non-owning owner. Pin the registered
            // consumer until stop removes the gate and joins active actions.
            retain();
            state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
            padVblank.fenceLoop = loop;
            padVblank.fenceDisplay = this;
            padVblank.fenceGate = padFenceGate = gate;
            IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
        } else OSSafeReleaseNULL(gate);
    }
    auto *completion = IOInterruptEventSource::interruptEventSource(this, &NativeLegacyDisplay::padFenceReady);
    if (completion) {
        if (loop->addEventSource(completion) == kIOReturnSuccess) {
            if (loop->getThread()) {
                completion->enable();
                state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
                padVblank.fenceSource = padFenceSource = completion;
                IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
            } else loop->removeEventSource(completion);
        }
        if (!padFenceSource) completion->release();
    }
    if (auto *hzGate = IOCommandGate::commandGate(this, &NativeLegacyDisplay::padHzAction)) {
        if (loop->addEventSource(hzGate) == kIOReturnSuccess) {
            retain();
            state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
            padVblank.hzDisplay = this;
            padVblank.hzGate = padHzGate = hzGate;
            IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
        } else OSSafeReleaseNULL(hzGate);
    }
    if (!padAutoHzTimer) {
        if (auto *t = IOTimerEventSource::timerEventSource(this, &NativeLegacyDisplay::padAutoHzIdleFired)) {
            if (loop->addEventSource(t) == kIOReturnSuccess) {
                padAutoHzTimer = t;
                unsigned autoEn = 0;
                PE_parse_boot_argn("opd2404-panel-auto-hz", &autoEn, sizeof(autoEn));
                __atomic_store_n(&opd2404_panel_auto_hz, autoEn ? 1 : 0, __ATOMIC_RELEASE);
                if (autoEn) padAutoHzTimer->setTimeoutMS(1000);
            } else {
                t->release();
            }
        }
    }
    opd2404_vblank_stats[0] = 2;
    {
        const uint32_t urMask = padIntfUnderrun[1] | padIntfUnderrun[2];
        const auto st = IOSimpleLockLockDisableInterrupt(padVblank.lock);
        if (padVblank.regs && !(padVblank.regs[0x1010 / 4] & urMask))
            padSetUnderrunIrqLocked(urMask, true);
        IOSimpleLockUnlockEnableInterrupt(padVblank.lock, st);
    }
    padArmVblank();
    if (padExtIrq.active) opd2404_ext_vblank_enable(true);
}
__attribute__((minsize)) void padStopVblank() {
    if (!padVblankSource) return;
    const auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    if (padVblank.registered) armcpu_spi_mask(padDisplayIntid, true);
    if (!padVblank.suspended) {
        padSetVblankLocked(false);
        padSetUnderrunIrqLocked(padAllUnderrun, false);
        if (padVblank.regs && padVblank.wbDoneMask) {
            padVblank.regs[0x1010 / 4] = padVblank.regs[0x1010 / 4] & ~padVblank.wbDoneMask;
            padVblank.regs[0x1018 / 4] = padVblank.wbDoneMask;
        }
    }
    padVblank.wbDoneMask = padVblank.wbDoneSeen = 0u;
    padVblank.wbIrqSource = nullptr;
    padClearGpuWaitLocked();
    padVblank.fenceSource = nullptr;
    padVblank.fenceGate = nullptr;
    padVblank.fenceLoop = nullptr;
    padVblank.fenceDisplay = nullptr;
    padVblank.hzGate = nullptr;
    padVblank.hzDisplay = nullptr;
    padVblank.source = nullptr;
    padVblank.irqSource = nullptr;
    padVblank.regs = nullptr;
    padVblank.registerMap = nullptr;
    padVblank.absolute = padVblank.continuous = 0;
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
    if (padFenceGate) {
        getWorkLoop()->removeEventSource(padFenceGate);
        OSSafeReleaseNULL(padFenceGate);
        release();
    }
    if (padHzGate) {
        getWorkLoop()->removeEventSource(padHzGate);
        OSSafeReleaseNULL(padHzGate);
        release();
    }
    if (padAutoHzTimer) {
        padAutoHzTimer->cancelTimeout();
        getWorkLoop()->removeEventSource(padAutoHzTimer);
        OSSafeReleaseNULL(padAutoHzTimer);
    }
    if (padFenceSource) {
        padFenceSource->disable();
        getWorkLoop()->removeEventSource(padFenceSource);
        OSSafeReleaseNULL(padFenceSource);
    }
    if (padWbIrqSource) {
        padWbIrqSource->disable();
        getWorkLoop()->removeEventSource(padWbIrqSource);
        OSSafeReleaseNULL(padWbIrqSource);
    }
    if (padVblankIrqSource) {
        padVblankIrqSource->disable();
        getWorkLoop()->removeEventSource(padVblankIrqSource);
        OSSafeReleaseNULL(padVblankIrqSource);
    }
    padVblankSource->cancelTimeout();
    getWorkLoop()->removeEventSource(padVblankSource);
    OSSafeReleaseNULL(padVblankSource);
    padLastNotify = padLastHwNotify = 0;
    caiReadyAt=caiQueryAt=0;
}

static IOReturn padRetiredFence(OSObject *owner, void *value, void *gate, void *, void *) {
    auto *self = static_cast<NativeLegacyDisplay *>(owner);
    const auto flags = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    const bool ready = padVblank.fenceGate == gate && padVblank.nextWait == uintptr_t(value) &&
                       padVblank.snapshotReady && padVblank.fenceOwner == self->fenceFor;
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, flags);
    if (!ready) return kIOReturnNotReady;
    self->fenceTimer->cancelTimeout();
    __atomic_fetch_add(&opd2404_fence_gate[0], 1u, __ATOMIC_RELAXED);
    self->fenceTick();
    return kIOReturnSuccess;
}

static void padFenceReady(OSObject *owner, IOInterruptEventSource *sender, int) {
    auto *self = static_cast<NativeLegacyDisplay *>(owner);
    const auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    const bool ready = padVblank.fenceSource == sender && padVblank.snapshotReady &&
                       padVblank.fenceOwner == self->fenceFor;
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
    if (!ready) return;
    // The software event and the bounded timer share the framebuffer gate.
    self->fenceTimer->cancelTimeout();
    self->padInFenceAction = true;
    self->fenceTick();
    self->padInFenceAction = false;
}

// True only if a post-registration query proves completion on this very ticket.
bool padWaitForGpu(const OriginalLegacySwapRequest *request, bool captured, uint32_t target,
                   uint32_t &issued, uint32_t &retired) {
    if (!padVblankSource) {
        fenceTimer->setTimeoutUS(padReady && !padUseSlots ? 1000 : 200);
        return false;
    }
    const unsigned fallbackUs = captured ? 1000 : 200;
    // Do no phase work on first registration. Keep deadline computation
    // outside the IRQ lock, but revalidate the active ticket under it.
    const auto priorTicket=captured ? __atomic_load_n(&padVblank.activeWait,__ATOMIC_ACQUIRE) : 0;
    unsigned retryUs=0;
    uint64_t retryAt=0;
    if (priorTicket && padHaveDirectCounter && !padBlanked && !padChangingMode && !padCanceled &&
        caiUsePanelTiming() && __atomic_load_n(&opd2404_fence_gate[0],__ATOMIC_RELAXED)>=32) {
        const uint64_t now=mach_absolute_time();
        retryUs=cai_timing::retryDelayUs(now,padLastLatchAbs,caiPanelPeriod(),caiPhase);
        if (retryUs) {
            uint64_t ticks=0;
            nanoseconds_to_absolutetime(uint64_t(retryUs)*1000,&ticks);
            retryAt=now+ticks;
        }
    }
    const auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    if (padVblank.fenceOwner == request && padVblank.targetKnown == captured &&
        (!captured || padVblank.fenceTarget == target)) {
        // The timer may have fired while the GPU worker was reading both
        // rings. Let it finish the same wait through a busy polling retry.
        const bool tuned=retryUs && !padVblank.snapshotReady && !padVblank.suspended &&
            padVblank.fenceGate && priorTicket==__atomic_load_n(&padVblank.activeWait,__ATOMIC_RELAXED) &&
            fenceTimer->wakeAtTime(kIOTimeOptionsWithLeeway,retryAt,0)==kIOReturnSuccess;
        if (!tuned) fenceTimer->setTimeoutUS(padVblank.snapshotReady ? 1 : fallbackUs);
        IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
        cai_timing::note(cai_timing::FenceRetries);
        if (tuned) cai_timing::note(retryUs>fallbackUs ? cai_timing::FenceBackoff : cai_timing::FenceNearEdge);
        return false;
    }
    // Program the bounded fallback before publishing the target. A GPU
    // completion can then only move the deadline earlier.
    fenceTimer->setTimeoutUS(fallbackUs);
    padVblank.fenceTimer = fenceTimer;
    padVblank.fenceOwner = request;
    padVblank.targetKnown = captured;
    padVblank.fenceTarget = target;
    padVblank.snapshotReady = false;
    ++padVblank.nextWait;
    if (!padVblank.nextWait) ++padVblank.nextWait;
    __atomic_add_fetch(&opd2404_gpu_fence_wakeups[0], 1u, __ATOMIC_RELAXED);
    const uint64_t ticket=padVblank.nextWait;
    __atomic_store_n(&padVblank.activeWait, ticket, __ATOMIC_RELEASE);
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
    if (captured && ticket==opd2404_display_gpu_wait_ticket()) {
        uint32_t latest=0,done=0;
        cai_timing::note(cai_timing::Recheck);
        if (opd2404_frame_fences(&latest,&done)==1 && cai_timing::reached(target,latest,done)) {
            cai_timing::note(cai_timing::Found);
            // We're already on the framebuffer gate. Claim only our own live
            // ticket under the same lock as the GPU callback. If it won, leave
            // its snapshot, event and fallback timer untouched.
            const auto flags = IOSimpleLockLockDisableInterrupt(padVblank.lock);
            const bool ours = __atomic_load_n(&padVblank.activeWait, __ATOMIC_RELAXED) == ticket &&
                padVblank.fenceOwner == request && padVblank.targetKnown && padVblank.fenceTarget == target &&
                padVblank.fenceTimer == fenceTimer && !padVblank.snapshotReady && !padVblank.suspended;
            if (ours) padClearGpuWaitLocked();
            IOSimpleLockUnlockEnableInterrupt(padVblank.lock, flags);
            if (ours) {
                fenceTimer->cancelTimeout();
                issued = latest;
                retired = done;
                return true;
            }
        }
    }
    return false;
}

void padEndGpuWait() {
    if (!padVblankSource) return;
    const auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
    padClearGpuWaitLocked();
    IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
}

// A writer that acquired the GPU lock before this publication is included
// in the following fence snapshot. Later writers see the reservation when
// resolving the manifest under that same lock. Never hold the display gate
// while sleeping for a producer to finish.
void padReserveScanout(const OriginalLegacySwapRequest *request, const PadSwapPlan &plan) {
    if (padReservedFor && padReservedFor!=request) padReleaseReservations();
    if (padReservedSlots || padPending) return;
    for (unsigned l=0;l<kPadLayers;++l) {
        const auto &layer=plan.layers[l];
        if (!layer.active || !layer.updated || layer.video.enabled() ||
            !layer.surface) continue;
        const bool scaled=layer.geom.scaled();
        auto *mem=native_legacy_surface_descriptor(layer.surface);
        if (!mem || !mem->metaCast("IOMemoryDescriptor")) continue;
        int slot=-1;
        const uint32_t fmt=native_legacy_surface_format(layer.surface);
        const bool fp16=(fmt==0x52476841u);
        const bool bgra=(fmt==0x42475241u);
        if (scaled || fp16) {
            slot=directSlot(layer.surface,mem);
        } else {
            // Also protect unscaled direct-scanout RGB surfaces backed by a UBWC4
            // companion (e.g. 3000x2030/3000x2120 'BGRA' app swapchains) and linear
            // 'BGRA' panel framebuffers. Avoid premature slot allocation for '&BGA'.
            for (unsigned k=0;k<kDirectSlots;++k) {
                if (directSlots[k].surface==layer.surface && directSlots[k].memory==mem &&
                    (!&opd2404_ubwc_companion_matches ||
                     opd2404_ubwc_companion_matches(padSlotIosPa0[k],padSlotCompMem[k],padSlotUbwc[k].active))) {
                    slot=int(k);
                    break;
                }
            }
            if (slot<0 && bgra)
                slot=directSlot(layer.surface,mem);
        }
        if (slot<0 || (!scaled && !fp16 && !bgra && !padSlotCompMem[slot])) continue;
        if (fp16 && padSwapProbesEnabled()) padDpuCount(caiFp16[0]);
        padReservedFor=request;
        padReservedSlots|=1u<<slot;
        __atomic_store_n(padPlaneUse.preparing+l,directSlots[slot].physical,__ATOMIC_RELEASE);
        padDpuCount(padPlaneUse.reserved);
    }
    padPublishScanoutKeys();
}
void padReleaseReservations() {
    if (!padReservedSlots) { padPublishScanoutKeys(); return; }
    bool canceled=false;
    for (unsigned l=0;l<kPadLayers;++l) {
        const auto key=__atomic_exchange_n(padPlaneUse.preparing+l,0,__ATOMIC_ACQ_REL);
        if (key && key!=__atomic_load_n(padPlaneUse.next+l,__ATOMIC_ACQUIRE)) {
            padDpuCount(padPlaneUse.canceled);
            canceled=true;
        }
    }
    padReservedSlots=0;
    padReservedFor=nullptr;
    padPublishScanoutKeys();
    if (canceled && opd2404_scanout_released) opd2404_scanout_released();
}

// Slots pin the exact pages currently visible to the DPU, including a
// compressed companion. Do not infer an address from an unwired descriptor.
// New surfaces, partial aliases and incomplete manifests use the old path.
bool padProducerFences(const OriginalLegacySwapRequest *request, uint32_t *issued, uint32_t *retired,
                       bool &busy) {
    busy=false;
    if (!&opd2404_surface_fences || !padUseSlots || padBlanked) {
        padDpuCount(padDpuPerf.noSurface);
        return false;
    }
    PadSwapPlan plan{};
    // Reuse the existing lookup under padValLock. No additional timestamps
    // outside the sampling window on a normal boot, or on a fence retry.
    uint64_t acceptedUs=0;
    const bool sample=!fenceSince && !wbWaitSince && padMeasuredSwap==request &&
        (caiLayout.enabled==1 || cai_timing::observing(caiQueryAt));
    if (!padCopyValidatedPlan(request, &plan, sample ? &acceptedUs : nullptr) || plan.blank) {
        padDpuCount(padDpuPerf.noPlan);
        return false;
    }
    if (acceptedUs) r5AcceptedUs = acceptedUs;
    if (acceptedUs) cai_timing::validationPhase(acceptedUs,padLastLatchAbs,caiQueryAt,
                                               caiPanelPeriod(),padMissStage==BeforeFenceQuery);
    padReserveScanout(request,plan);
    PadDpuSurface keys[kPadLayers] = {};
    unsigned n = 0;
    for (const auto &layer : plan.layers) {
        if (!layer.updated || !layer.active) continue;
        bool found = false;
        uint32_t *miss=&padDpuPerf.newSlot;
        for (unsigned k = 0; k < kDirectSlots; ++k) {
            const auto &slot = directSlots[k];
            if (slot.surface != layer.surface) continue;
            miss=&padDpuPerf.descriptor;
            if (!slot.memory || !slot.iova ||
                slot.memory != native_legacy_surface_descriptor(layer.surface)) continue;
            miss=&padDpuPerf.companion;
            if (!&opd2404_ubwc_companion_matches ||
                !opd2404_ubwc_companion_matches(padSlotIosPa0[k], padSlotCompMem[k], padSlotUbwc[k].active))
                continue;
            keys[n] = {slot.physical,padSlotMid[k],padSlotLast[k],slot.iova,padSlotPages[k],padSlotMapping[k]};
            ++n;
            found = true;
            break;
        }
        if (!found) { padDpuCount(*miss); return false; }
    }
    uint32_t status = 0;
    if (!n) { padDpuCount(padDpuPerf.empty); return false; }
    if (!opd2404_surface_fences(keys, n, issued, retired, &status)) {
        unsigned reason=status&0xff;
        busy=reason==3;
        if (reason==4 || reason==9 || reason==10) padDpuPerf.lastAliases=status>>8;
        padDpuCount(padDpuPerf.refused[reason<11 ? reason : 0]);
        return false;
    }
    if (padMeasuredSwap == request && int32_t(*issued-*retired)>0)
        r5PendingProducer = *issued;
    padDpuCount(padDpuPerf.precise);
    if (int32_t(*issued-*retired)>0) padDpuCount(padDpuPerf.pendingExact);
    if (status & 0x100u) padDpuCount(padDpuPerf.unrelated);
    if ((status&0xff) == 2) padDpuCount(padDpuPerf.skipped);
    return true;
}

int padQuerySwapFences(const OriginalLegacySwapRequest *request, uint32_t *issued, uint32_t *retired) {
    // The family gate keeps the previous latch and this queue head stable
    // across retries. Only sample the panel when starting a new fence wait.
    if (!fenceSince) {
        padMeasuredSwap = padHaveDirectCounter && padUseSlots && !padBlanked ? request : nullptr;
        padSawReadyFence = false;
        r5Recheck = wbWaitSince != 0;
        r5PendingProducer = 0;
        r5AcceptedUs = 0;
        caiReadyAt=0; caiQueryAt=padMeasuredSwap ? mach_absolute_time() : 0;
        if (padMeasuredSwap) {
            padMissStage = padRead(0x360ac) != padLastCounter[0] || padRead(0x370ac) != padLastCounter[1]
                ? BeforeFenceQuery : CleaningToProgram;
        }
    }
    if (padVblankSource && fenceSince) {
        const auto state = IOSimpleLockLockDisableInterrupt(padVblank.lock);
        const bool ready = padVblank.fenceOwner == request && padVblank.snapshotReady;
        if (ready) {
            *issued = padVblank.issued;
            *retired = padVblank.retired;
            uint64_t ns = 0;
            absolutetime_to_nanoseconds(mach_absolute_time() - padVblank.readyAt, &ns);
            const bool crossed = padSwapProbesEnabled() && !padVblank.suspended && padVblank.regs &&
                (padRead(0x360ac) != padVblank.readyFrame[0] || padRead(0x370ac) != padVblank.readyFrame[1]);
            if (padInFenceAction) __atomic_fetch_add(&opd2404_fence_dispatch[0], 1, __ATOMIC_RELAXED);
            __atomic_fetch_add(&opd2404_fence_dispatch[1], ns / 1000, __ATOMIC_RELAXED);
            if (crossed) __atomic_fetch_add(&opd2404_fence_dispatch[2], 1, __ATOMIC_RELAXED);
            cai_timing::note(cai_timing::Wake);
            __atomic_add_fetch(&opd2404_gpu_fence_snapshots, 1u, __ATOMIC_RELAXED);
            padVblank.snapshotReady = false;
        }
        IOSimpleLockUnlockEnableInterrupt(padVblank.lock, state);
        if (ready) {
            if (!fenceCaptured && padDeferredFence==request) {
                padDeferredFence=nullptr;
                // Before the first successful query a completion wakeup
                // reports the entire queue. If it still has work, resolve
                // the producer on the unchanged head before adopting that
                // queue tail. The original snapshot remains a safe fallback.
                if (int32_t(*issued-*retired)<=0) {
                    padDpuCount(padDpuPerf.idleWake);
                    return 1;
                }
                uint32_t target=0,done=0;
                bool busy=false;
                if (padProducerFences(request,&target,&done,busy)) {
                    padDpuCount(padDpuPerf.resolvedWake);
                    if (int32_t(*issued-target)>0) padDpuCount(padDpuPerf.shortWake);
                    *issued=target;
                    *retired=done;
                    return 1;
                }
                padDpuCount(padDpuPerf.global);
                padDpuCount(padDpuPerf.pendingGlobal);
                padDpuCount(padDpuPerf.globalWake);
            }
            return 1;
        }
    }
    if (!fenceCaptured) {
        const bool retry=padDeferredFence==request;
        bool busy=false;
        if (padProducerFences(request,issued,retired,busy)) {
            if (retry) padDpuCount(padDpuPerf.resolvedTimer);
            padDeferredFence=nullptr;
            return 1;
        }
        // Both queries acquire g.lock. Do not issue a second try-lock
        // for the whole queue after the scoped query lost the same race.
        if (busy) {
            if (!retry) padDpuCount(padDpuPerf.deferred);
            padDeferredFence=request;
            return 0;
        }
        padDeferredFence=nullptr;
        padDpuCount(padDpuPerf.global);
        const int ready=opd2404_frame_fences(issued,retired);
        if (ready!=1) padDpuCount(padDpuPerf.noSnapshot);
        else if (int32_t(*issued-*retired)>0) padDpuCount(padDpuPerf.pendingGlobal);
        return ready;
    }
    return opd2404_frame_fences(issued, retired);
}

void padMarkReadyFence(const OriginalLegacySwapRequest *request) {
    if (padMeasuredSwap != request) return;
    padSawReadyFence = true;
    caiReadyAt=mach_absolute_time();
    if (padHaveDirectCounter && padLastLatchAbs && caiQueryAt>=padLastLatchAbs &&
        caiReadyAt>=caiQueryAt && caiReadyAt-padLastLatchAbs<4*caiPanelPeriod()) {
        cai_timing::note(cai_timing::Phases);
        cai_timing::elapsed(cai_timing::QueryNs,padLastLatchAbs,caiQueryAt);
        cai_timing::elapsed(cai_timing::WaitNs,caiQueryAt,caiReadyAt);
        cai_timing::elapsed(cai_timing::ReadyNs,padLastLatchAbs,caiReadyAt);
        if (caiReadyAt>padLastLatchAbs && caiReadyAt-padLastLatchAbs>=caiPanelPeriod())
            cai_timing::note(cai_timing::Late);
    }
    if (padMissStage == CleaningToProgram &&
        (padRead(0x360ac) != padLastCounter[0] || padRead(0x370ac) != padLastCounter[1]))
        padMissStage = WaitingForFence;
}

void padForgetSwapFence(const OriginalLegacySwapRequest *request) {
    if (padReservedFor==request) padReleaseReservations();
    if (padDeferredFence==request) padDeferredFence=nullptr;
    if (request && wbWaitFor == request) {
        if (wbWaitSince && !padPending && !gpuRequest && !latchRequest) transferred = false;
        wbWaitFor = nullptr;
        wbWaitSince = 0;
    }
    if (request && fenceFor == request) {
        padEndGpuWait();
        if (fenceSince && !padPending && !gpuRequest && !latchRequest) transferred = false;
        fenceFor = nullptr;
        fenceSince = 0;
        fenceTarget = 0;
        fenceCaptured = false;
        fenceSlow = false;
    }
}

IOMemoryMap *padMapSource(IOMemoryDescriptor *descriptor, bool preserveCache) {
    // WindowServer rotates a small set of IOSurfaces. Keep their read-only CPU
    // views while in use. On the direct DPU path use kIOMapDefaultCache
    // (MAP_MEM_NOOP) so write-combined swap surfaces keep their VM_WIMG_WCOMB
    // page attribute instead of being overwritten to VM_WIMG_COPYBACK.
    PadSourceView *oldest = &padSources[0];
    for (auto &entry : padSources) {
        if (entry.descriptor == descriptor && entry.view && entry.preserveCache == preserveCache) {
            entry.lastUse = ++padUse;
            entry.view->retain();
            ++opd2404_source_views[0];
            return entry.view;
        }
        if (entry.lastUse < oldest->lastUse) oldest = &entry;
    }
    OSSafeReleaseNULL(oldest->view);
    oldest->descriptor = nullptr;
    oldest->lastUse = 0;
    oldest->preserveCache = false;
    ++opd2404_source_views[1];
    const IOOptionBits cache = preserveCache ? kIOMapDefaultCache : kIOMapCopybackCache;
    auto *view = descriptor->map(kIOMapAnywhere | kIOMapReadOnly | cache);
    if (view) {
        // IOMemoryMap holds the descriptor. Keep one view reference in this slot.
        view->retain();
        *oldest = {descriptor, view, ++padUse, preserveCache};
    }
    return view;
}

static IOMemoryMap *padMapWindow(uint32_t address, unsigned length, IOOptionBits cache) {
    auto *memory = IODeviceMemory::withRange(address, length);
    auto *map = memory ? memory->map(kIOMapAnywhere | cache) : nullptr;
    OSSafeReleaseNULL(memory);
    return map;
}
static unsigned padPipe(unsigned i) { return 0x5000 + 0x2000 * i; }
static unsigned padDma(unsigned i) { return 0x25000 + 0x2000 * i; }
static unsigned padLm(unsigned i) { return 0x45000 + 0x1000 * i; }
bool padReserveTail() {
    if (!primary || !bootMapping || bootMapping->getPhysicalAddress() != padBase ||
        bootMapping->getLength() != 12000 * padHeight) return false;
    for (unsigned i = 0; i < padChunks; ++i) {
        if (padBacking[i]) continue;
        const unsigned row = i * padChunkRows;
        const unsigned count = padHeight - row < padChunkRows ? padHeight - row : padChunkRows;
        padBacking[i] = padMapWindow(padTail + row * padPitch, count * padPitch, kIOMapWriteCombineCache);
        if (!padBacking[i]) { opd2404_flip_stats[0] = 10 + i; return false; }
        padChunkBase[i] = padBacking[i]->getVirtualAddress();
    }
    return true;
}
// IORegistry reads sample the counter and clock on the tablet. No registry
// allocation or serialization occurs while the display workloop latches a swap.
static __attribute__((minsize)) bool padSerializeScanout(void *, void *, OSSerialize *serializer) {
    static const char *const keys[] = {"NextRefresh", "BeforeProgramOnly", "AfterProgramOnly",
        "BeforeAndAfterProgram", "BeforeFenceQuery", "UntilFenceReady", "SurfaceSetup", "CleanToProgram", "Unobserved"};
    static_assert(sizeof(opd2404_display_cadence) / sizeof(uint32_t) == 2 + sizeof(keys) / sizeof(*keys));
    uint32_t count = 0, cadence[sizeof(keys) / sizeof(*keys)] = {};
    uint64_t ns = 0;
    bool stable = false;
    for (unsigned attempt = 0; attempt < 3 && !stable; ++attempt) {
        const auto start = __atomic_load_n(&padScanoutGeneration, __ATOMIC_ACQUIRE);
        count = __atomic_load_n(&opd2404_direct_latches, __ATOMIC_RELAXED);
        absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
        if (start & 1) continue;
        for (unsigned i = 0; i < sizeof(keys) / sizeof(*keys); ++i)
            cadence[i] = __atomic_load_n(&opd2404_display_cadence[2 + i], __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        stable = __atomic_load_n(&padScanoutGeneration, __ATOMIC_RELAXED) == start;
    }
    auto *sample = OSDictionary::withCapacity(2 + sizeof(keys) / sizeof(*keys));
    if (!sample) return false;
    auto setNumber = [&](const char *key, uint64_t value, unsigned bits) {
        auto *number = OSNumber::withNumber(value, bits);
        if (!number) return false;
        const bool ok = sample->setObject(key, number);
        number->release();
        return ok;
    };
    bool ok = setNumber("DirectLatches", count, 32) && setNumber("UptimeNS", ns, 64);
    for (unsigned i = 0; stable && ok && i < sizeof(keys) / sizeof(*keys); ++i)
        ok = setNumber(keys[i], cadence[i], 32);
    ok = ok && sample->serialize(serializer);
    sample->release();
    return ok;
}
static bool padDisplayBusLive() {
    return opd2404_dpu_bus_live();
}
uint32_t padRead(unsigned offset) const { return padDpu[offset / 4]; }
void padWrite(unsigned offset, uint32_t value) {
    padDpu[offset/4]=value;
    ++padRegWrites;
}
__attribute__((minsize)) void padConfigureUbwc() {
    // MDSS global registers live at offset zero, before MDP_TOP. Only
    // change the global format while the qualified linear GOP owns CTL0.
    // Bank XOR depends on stride and is invisible on the native UI pitch.
    constexpr unsigned reg[] = {0x144,0x150,0x154};
    constexpr uint32_t target[] = {padUbwcStatic,3u,1u}; // SDE UBWC 4.3
    padUbwcDiag.decoder=padRead(0x58);
    bool match=true;
    for (unsigned i=0;i<3;++i) {
        padUbwcDiag.boot[i]=padRead(reg[i]);
        match &= padUbwcDiag.boot[i]==target[i];
    }
    if (!match && (padUbwcDiag.boot[0]!=0x102eu || padUbwcDiag.boot[1]!=3 ||
                   padUbwcDiag.boot[2]!=1)) {
        ++padUbwcDiag.rejected;
        return;
    }
    if (padUbwcDiag.decoder!=padUbwcVersion) {
        ++padUbwcDiag.rejected;
        return;
    }
    if (match) {
        __atomic_store_n(&padUbwcDiag.ready,1u,__ATOMIC_RELEASE);
        return;
    }
    if (padRead(0x170f4) || padRead(0x160ec) || padRead(0x170ec)) {
        ++padUbwcDiag.rejected;
        return;
    }
    for (unsigned i=0;i<3;++i) padWrite(reg[i],target[i]);
    __asm__ volatile("dsb sy" ::: "memory");
    for (unsigned i=0;i<3;++i) {
        if (padRead(reg[i])==target[i]) continue;
        for (unsigned n=0;n<3;++n) padWrite(reg[n],padUbwcDiag.boot[n]);
        __asm__ volatile("dsb sy" ::: "memory");
        ++padUbwcDiag.rejected;
        return;
    }
    ++padUbwcDiag.configured;
    __atomic_store_n(&padUbwcDiag.ready,1u,__ATOMIC_RELEASE);
}
static bool padAnyUnderrun() {
    return (__atomic_load_n(&padIrqDiag.underrun[1], __ATOMIC_RELAXED) |
            __atomic_load_n(&padIrqDiag.underrun[2], __ATOMIC_RELAXED)) != 0u;
}
void padUpdateDpuPerf(bool cwb) const {
    if (padBlanked || padDcsAsleep || !padReady) return;
    unsigned layers = 0u;
    bool scaled = false;
    for (unsigned l = 0u; l < kPadLayers; ++l) {
        if (!padCurActive[l]) continue;
        ++layers;
        if (padGeomScaled(padCurGeom[l])) scaled = true;
    }
    const bool dpActive = (opd2404_dpu_power_refmask() & OPD2404_DPU_CLIENT_DP) != 0u;
    opd2404_dpu_update_perf(padActivePanelHz ? padActivePanelHz : 120u,
                            layers ? layers : 1u, scaled, cwb, dpActive, padAnyUnderrun());
}
bool padEnsureDsiMaps() {
    static constexpr uint32_t kDsiAddr[2] = {0x0ae94000u, 0x0ae96000u};
    for (unsigned i = 0; i < 2u; ++i) {
        if (!padDsiHost[i]) {
            padDsiHostMap[i] = padMapWindow(kDsiAddr[i], 0x1000u, kIOMapInhibitCache);
            if (!padDsiHostMap[i]) return false;
            padDsiHost[i] = reinterpret_cast<volatile uint32_t *>(padDsiHostMap[i]->getVirtualAddress());
        }
    }
    return true;
}
__attribute__((minsize)) bool padQualify() {
    if (padTried) return padQualified;
    if (!primary || !bootMapping || bootMapping->getPhysicalAddress() != padBase ||
        bootMapping->getLength() < 12000 * padHeight) return false;
    opd2404_flip_stats[0] = 1;
    bool needCold = !padDisplayBusLive();
    if (!needCold) {
        padDpuMap = padMapWindow(0x0ae00000, 0x84000, kIOMapInhibitCache);
        if (!padDpuMap) return false;
        padDpu = reinterpret_cast<volatile uint32_t *>(padDpuMap->getVirtualAddress());
        needCold = (padRead(0x36000) != 1u || padRead(0x160f4) != 6u);
    }
    if (needCold) {
        padFormat = 0x237ffu;
        padPattern = 0x03020001u;
        padVig1OutXy = 750u;
        padActivePanelHz = 120u;
        if (!padColdBringup(true)) return false;
        __atomic_store_n(&opd2404_panel_mode[1], 120u, __ATOMIC_RELEASE);
        __atomic_store_n(&opd2404_panel_active_hz, 120, __ATOMIC_RELEASE);
        for (unsigned t = 0; t < 40u && padRead(0x16018); ++t) IOSleep(1);
    }
    padTried = true;
    if (padRead(0) != 0xa0000000 || padRead(0x160f4) != 6 ||
        padRead(0x160fc) != 0xf0000 || padRead(0x160e8) != 15 ||
        padRead(0x36000) != 1 || padRead(0x37000) != 1 || padRead(0x16018)) return false;
    opd2404_flip_stats[0] = 2;
    padFormat = padRead(padPipe(0) + 0x30);
    padPattern = padRead(padPipe(0) + 0x34);
    const unsigned rgbOrder = padPattern & 0xffffff;
    if (padFormat != 0x237ff || (rgbOrder != 0x020001 && rgbOrder != 0x010002)) return false;
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned p = padPipe(i);
        if (padRead(p) != 0x084802ee || padRead(p + 8) != i * 750 ||
            padRead(p + 0x14) != padBase || padRead(p + 0x24) != 12000 ||
            padRead(p + 0x30) != padFormat || padRead(p + 0x34) != padPattern) return false;
        padCtlLayerSaved[i] = padRead(0x16000 + i * 4);
        padQseedOpSaved[i] = padRead(p + 0xa04);
        padOpModeSaved[i] = padRead(p + 0x38);
        padFetchCfgSaved[i] = padRead(p + 0x48);
    }
    padConfigureUbwc();
    padQseedVersion = padRead(padPipe(0) + 0xa00);
    padVig1OutXy = padRead(padPipe(1) + 0x10);
    opd2404_dpu_detach_stats[24] = padCtlLayerSaved[0];
    opd2404_dpu_detach_stats[25] = padCtlLayerSaved[1];
    opd2404_dpu_detach_stats[26] = padCtlLayerSaved[2];
    opd2404_dpu_detach_stats[27] = padCtlLayerSaved[3];
    opd2404_dpu_detach_stats[28] = padQseedVersion;
    opd2404_dpu_detach_stats[29] = padQseedOpSaved[0];
    opd2404_dpu_detach_stats[30] = padVig1OutXy;
    opd2404_dpu_detach_stats[31] = padRead(0x45068);
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned p = padPipe(i);
        padDpuDiag.vig[i][0] = padRead(p + 0x00);
        padDpuDiag.vig[i][1] = padRead(p + 0x08);
        padDpuDiag.vig[i][2] = padRead(p + 0x0c);
        padDpuDiag.vig[i][3] = padRead(p + 0x10);
        padDpuDiag.vig[i][4] = padRead(p + 0x14);
        padDpuDiag.vig[i][5] = padRead(p + 0x24);
        padDpuDiag.vig[i][6] = padRead(p + 0x30);
        padDpuDiag.vig[i][7] = padRead(p + 0x34);
        padDpuDiag.vig[i][8] = padRead(p + 0x38);
        padDpuDiag.vig[i][9] = padRead(p + 0x100);
        padDpuDiag.vig[i][10] = padRead(p + 0x104);
        padDpuDiag.vig[i][11] = padRead(p + 0x108);
        const unsigned m = padLm(i);
        padDpuDiag.lm[i][0] = padRead(m + 0x00);
        padDpuDiag.lm[i][1] = padRead(m + 0x04);
        padDpuDiag.lm[i][2] = padRead(m + 0x08);
        padDpuDiag.lm[i][3] = padRead(m + 0x10);
        padDpuDiag.lm[i][4] = padRead(m + 0x68);
        padDpuDiag.lm[i][5] = padRead(m + 0x6c);
        padDpuDiag.lm[i][6] = padRead(m + 0x80);
        padDpuDiag.lm[i][7] = padRead(m + 0x84);
        padDpuDiag.ctl[0 + i] = padRead(0x16000 + i * 4);
        padDpuDiag.ctl[6 + i] = padRead(0x16040 + i * 4);
        padDpuDiag.ctl[10 + i] = padRead(0x16070 + i * 4);
        padDpuDiag.ctl[14 + i] = padRead(0x160a0 + i * 4);
    }
    padDpuDiag.ctl[4] = padRead(0x16014);
    padDpuDiag.ctl[5] = padRead(0x16018);
    padDpuDiag.ctl[20] = padRead(0x160e4);
    padDpuDiag.ctl[21] = padRead(0x160e8);
    padDpuDiag.ctl[22] = padRead(0x160f4);
    padDpuDiag.ctl[23] = padRead(0x160fc);
    padDpuDiag.bootUnderrun[0] = padRead(0x36268);
    padDpuDiag.bootUnderrun[1] = padRead(0x37268);
    padDpuDiag.valid = true;
    opd2404_flip_stats[0] = 3;
    padQualified = true;
    return true;
}
// The stock CSOT 60/120 Hz pair has identical clocks, active pixels, panel
// commands, and horizontal timing. Only VFP changes (2382 to 26 lines).
// Restore the exact firmware fetch trigger on handoff failure.
static constexpr unsigned padHTotal = 738, padSlowLines = 4712, padFastLines = 2356;

void padSetPeriods(volatile uint32_t *host[2], unsigned lines) {
    for (unsigned i = 0; i < 2; ++i) {
        host[i][0x1e8 / 4] = 1;  // Double-buffer the host timing.
        __asm__ volatile("dsb sy" ::: "memory");
        host[i][0x2c / 4] = ((lines - 1) << 16) | (padHTotal - 1);
        host[i][0x1e4 / 4] = 1;
        padWrite(0x36170 + 0x1000 * i, lines==padSlowLines ? 1720279u : padTiming(120)->fetchStart());
        padWrite(0x3600c + 0x1000 * i, lines * padHTotal);
    }
    __asm__ volatile("dsb sy" ::: "memory");
    padWrite(0x16110, 6);  // CTL0 drives INTF1 and INTF2.
    __asm__ volatile("dsb sy" ::: "memory");
    padWrite(0x16018, 1u << 31);
    __asm__ volatile("dsb sy" ::: "memory");
}

__attribute__((minsize)) void padSelectRefresh() {
    unsigned requested = 0;
    if (!primary || !bootMapping || !PE_get_default("opd2404-panel-120hz", &requested, sizeof(requested)) || requested != 1 ||
        opd2404_panel_mode[0]) return;
    opd2404_panel_mode[0] = 1;
    if (!padQualify()) return;
    opd2404_panel_mode[0] = 2;
    for (unsigned i = 0; i < 2; ++i) {
        const unsigned base = 0x36000 + 0x1000 * i;
        if (padRead(base + 8) != 0x02e20014 || padRead(base + 0xc) != padSlowLines * padHTotal ||
            padRead(base + 0x1c) != 154980 || padRead(base + 0x24) != 1719539 ||
            padRead(base + 4) != 0x80800000 || padRead(base + 0x170) != 1720279) return;
    }
    IOMemoryMap *maps[] = {padMapWindow(0x0ae94000, 0x1000, kIOMapInhibitCache),
                           padMapWindow(0x0ae96000, 0x1000, kIOMapInhibitCache)};
    volatile uint32_t *host[2] = {};
    uint32_t savedDb[2] = {};
    bool match = true;
    for (unsigned i = 0; i < 2; ++i) {
        if (!maps[i]) { match = false; continue; }
        host[i] = reinterpret_cast<volatile uint32_t *>(maps[i]->getVirtualAddress());
        savedDb[i] = host[i][0x1e8 / 4];
        if ((host[i][1] & 3) != 3 || host[i][0x2c / 4] != 0x126702e1 || savedDb[i] > 1) match = false;
    }
    if (match) {
        opd2404_panel_mode[0] = 3;
        padSetPeriods(host, padFastLines);
        IOSleep(40);
        const uint32_t first[] = {padRead(0x360ac), padRead(0x370ac)};
        const uint64_t start = mach_absolute_time();
        IOSleep(120);
        uint64_t ns = 0;
        absolutetime_to_nanoseconds(mach_absolute_time() - start, &ns);
        bool fast = ns && !(padRead(0x16018) & (1u << 31));
        for (unsigned i = 0; i < 2; ++i) {
            uint32_t frames = padRead(0x360ac + 0x1000 * i) - first[i];
            unsigned hz = ns ? static_cast<unsigned>((frames * 1000000000ull + ns / 2) / ns) : 0;
            opd2404_panel_mode[2 + i] = hz;
            if (hz < 108 || hz > 132 || host[i][0x2c / 4] != 0x093302e1 ||
                padRead(0x3600c + 0x1000 * i) != padFastLines * padHTotal) fast = false;
        }
        if (fast) {
            __atomic_store_n(&opd2404_panel_mode[1], 120u, __ATOMIC_RELEASE);
            __atomic_store_n(&opd2404_panel_active_hz, 120, __ATOMIC_RELEASE);
            padActivePanelHz = 120u;
            opd2404_panel_mode[0] = 4;
            for (unsigned i = 0; i < 2; ++i) {
                host[i][0x1e8 / 4] = savedDb[i];
                padDsiHostMap[i] = maps[i];
                padDsiHost[i] = host[i];
                padDsiSavedDb[i] = savedDb[i];
                maps[i] = nullptr;
            }
            __asm__ volatile("dsb sy" ::: "memory");
        } else {
            padSetPeriods(host, padSlowLines);
            IOSleep(40);
            opd2404_panel_mode[0] = 5;
            for (unsigned i = 0; i < 2; ++i) host[i][0x1e8 / 4] = savedDb[i];
            __asm__ volatile("dsb sy" ::: "memory");
        }
    }
    for (auto &map : maps) OSSafeReleaseNULL(map);
}
#include "PadDpuPanel.inc"
#include "PadDpuDsc.inc"
#include "PadDpuColor.inc"
#include "PadDpuWriteback.inc"
static unsigned padAutoNextHz(unsigned cur, unsigned maxHz, bool up) {
    static constexpr unsigned kRates[7] = {30u, 48u, 50u, 60u, 90u, 120u, 144u};
    if (up) {
        if (cur < 120u && maxHz >= 120u) return 120u; // snappy ProMotion wake from idle/scroll
        for (unsigned r : kRates) if (r > cur && r <= maxHz) return r;
        return maxHz;
    }
    unsigned best = 30u;
    for (unsigned r : kRates) if (r <= cur && r <= maxHz) best = r;
    return best;
}
void padAutoHzObserveSwap(uint64_t nowAbs) {
    const int mode = __atomic_load_n(&opd2404_panel_auto_hz, __ATOMIC_ACQUIRE);
    if (!mode || padBlanked) return;
    const unsigned maxHz = (mode >= 2) ? 144u : 120u;
    uint64_t nowNs = 0;
    absolutetime_to_nanoseconds(nowAbs, &nowNs);
    const unsigned curHz = padActivePanelHz ? padActivePanelHz : 120u;
    const bool backlog = pendingSwapRequest() != nullptr;
    const uint64_t upThreshNs = 1000000000ULL / (curHz + 10u);
    const uint64_t dtNs = (padAutoLastSwapNs && nowNs > padAutoLastSwapNs) ? (nowNs - padAutoLastSwapNs) : 0ULL;
    if (curHz < maxHz && (backlog || (dtNs && dtNs < upThreshNs))) {
        if (++padAutoFastStreak >= 2u) {
            const unsigned target = padAutoNextHz(curHz, maxHz, true);
            if (target != curHz) (void)padSwitchPanelHz(target);
            padAutoWinStartNs = nowNs;
            padAutoWinSwaps = 0u;
            padAutoFastStreak = 0u;
        }
    } else if (!backlog && (!dtNs || dtNs >= 1000000000ULL / curHz)) {
        padAutoFastStreak = 0u;
    }
    padAutoLastSwapNs = nowNs;
    if (!padAutoWinStartNs) padAutoWinStartNs = nowNs;
    ++padAutoWinSwaps;
    if (nowNs >= padAutoWinStartNs + 1000000000ULL) {
        if (curHz > 30u && padAutoFastStreak == 0u) {
            static constexpr unsigned kRates[7] = {30u, 48u, 50u, 60u, 90u, 120u, 144u};
            unsigned want = 30u;
            for (unsigned r : kRates) {
                if (r > maxHz) break;
                if (padAutoWinSwaps <= r + 2u) { want = r; break; }
                want = r;
            }
            if (want < curHz) (void)padSwitchPanelHz(want);
        }
        padAutoWinStartNs = nowNs;
        padAutoWinSwaps = 0u;
    }
    if (padAutoHzTimer && padActivePanelHz > 30u)
        padAutoHzTimer->setTimeoutMS(padActivePanelHz > 60u ? 500 : 1800);
}
static void padAutoHzIdleFired(OSObject *owner, IOTimerEventSource *) {
    auto *self = static_cast<NativeLegacyDisplay *>(owner);
    if (!__atomic_load_n(&opd2404_panel_auto_hz, __ATOMIC_ACQUIRE) || self->padBlanked || self->padPending) return;
    if (self->padActivePanelHz <= 30u) return;
    uint64_t nowNs = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &nowNs);
    const uint64_t idleNs = self->padAutoLastSwapNs ? (nowNs - self->padAutoLastSwapNs) : 3000000000ULL;
    const unsigned target = (self->padActivePanelHz > 60u) ? (idleNs >= 400000000ULL ? 60u : 0u)
                                                           : (idleNs >= 2000000000ULL ? 30u : 0u);
    if (target) {
        const IOReturn rc = self->padSwitchPanelHz(target);
        if (rc == kIOReturnBusy && self->padAutoHzTimer) self->padAutoHzTimer->setTimeoutMS(50);
        else if (rc == kIOReturnSuccess && target > 30u && self->padAutoHzTimer)
            self->padAutoHzTimer->setTimeoutMS(1800);
    } else if (self->padAutoHzTimer) {
        self->padAutoHzTimer->setTimeoutMS(400);
    }
}
__attribute__((minsize)) bool padColdBringup(bool pulseReset) {
    const auto *mode = padTiming(padActivePanelHz ? padActivePanelHz : 120u);
    if (!mode) return false;
    const bool dpActive = (opd2404_dpu_power_refmask() & OPD2404_DPU_CLIENT_DP) != 0u;
    const bool wasDown = !opd2404_dpu_bus_live();
    if (!opd2404_dpu_power_ref(OPD2404_DPU_CLIENT_INTERNAL, true)) { padPanelDiag.failure = 10; return false; }
    if (!padDpuMap) {
        padDpuMap = padMapWindow(0x0ae00000u, 0x84000u, kIOMapInhibitCache);
        if (!padDpuMap) { padPanelDiag.failure = 10; return false; }
        padDpu = reinterpret_cast<volatile uint32_t *>(padDpuMap->getVirtualAddress());
    }
    if (&native_ufs_dpu_smmu_rearm) (void)native_ufs_dpu_smmu_rearm();
    if (wasDown) (void)opd2404_dpu_vbif_init();
    opd2404_dpu_invalidate_qos_cache();
    if (!opd2404_dpu_dsi_power_on(false)) { padPanelDiag.failure = 11; return false; }
    IOSleep(1);
    if (!padEnsureDsiMaps()) { padPanelDiag.failure = 11; return false; }
    if (!padEnsureDscCold()) { padPanelDiag.failure = 11; return false; }
    // Send all LP11 panel reset & DCS/PPS init BEFORE starting CTL0 or enabling video mode:
    // triggering CTL_START/CTL_PERIPH_FLUSH while DSI_CTRL is in command-only mode (0x1f5)
    // latches CMD_MODE_MDP_BUSY (0x5) and blocks subsequent DMA SW triggers (0x8007).
    if (!padResetMap) padResetMap = padMapWindow(0x0f185000u, 0x1000u, kIOMapInhibitCache);
    if (pulseReset) (void)padPulsePanelReset();
    if (!padSendDcs(padDcsOn)) { padPanelDiag.failure = 12; return false; }
    if (padDsc && padDsc->verified && !padDscSendPps()) { padPanelDiag.failure = 13; return false; }
    if (!padSameDcs(mode->select, padPanelModes[0].select) && !padSendDcs(mode->select)) { padPanelDiag.failure = 14; return false; }
    if (padCabcMode && padSetCabc(padCabcMode) != kIOReturnSuccess) { padPanelDiag.failure = 14; return false; }
    opd2404_dpu_dsi_set_video(true);
    const uint32_t savedIntrEn = dpActive ? (padRead(0x1010u) & (padExtVblank | padIntfUnderrun[0])) : 0u;
    const pad_dpu::bringup::Timing tm{
        mode->hpw, mode->hbp, mode->hfp, mode->vpw, mode->vbp, mode->vfp, padWidth, padHeight
    };
    const uint32_t fmt = padFormat ? padFormat : 0x237ffu;
    const uint32_t pat = padPattern ? padPattern : 0x03020001u;
    const uint32_t fetchCfg = padFetchCfgSaved[0] ? padFetchCfgSaved[0] : 0x87u;
    // Program VIG0..3 FDT QoS/CDP before CTL_START/INTF_EN to avoid frame-0 underruns.
    for (unsigned i = 0; i < 4u; ++i)
        opd2404_dpu_setup_pipe_qos(i, false, false, true, true);
    pad_dpu::bringup::programCore(
        [this](uint32_t off, uint32_t v) { padWrite(off, v); },
        padDsc->lane, tm, padBase, padUbwcStatic, fmt, pat, fetchCfg);
    if (savedIntrEn) padWrite(0x1010u, savedIntrEn);
    __asm__ volatile("dsb sy" ::: "memory");
    if (mode->hz != 120u) padApplyPeriods(*mode);
    padWrite(0x3608cu, 0x11u);
    padWrite(0x3708cu, 0x11u);
    padWrite(0x360a8u, 3u);
    padWrite(0x370a8u, 3u);
    // Start master INTF1 first (sde_encoder_phys_vid.c:1261); mirror to INTF2 only if needed.
    padWrite(0x36000u, 1u);
    __asm__ volatile("dsb sy" ::: "memory");
    if (!(padRead(0x37000u) & 1u)) padWrite(0x37000u, 1u);
    __asm__ volatile("dsb sy" ::: "memory");
    if (!padConfirmPeriods(*mode)) { padPanelDiag.failure = 15; return false; }
    padPanelDiag.failure = 0;
    padDmaInited = false;
    padInitDmaPipes();
    padSuspendIrqs(false);
    if (padVblankSource && padVblank.lock) {
        const auto st = IOSimpleLockLockDisableInterrupt(padVblank.lock);
        padVblank.regs = padDpu;
        padVblank.registerMap = padDpuMap;
        padSetUnderrunIrqLocked(padIntfUnderrun[1] | padIntfUnderrun[2], true);
        IOSimpleLockUnlockEnableInterrupt(padVblank.lock, st);
    }
    padDma45Inited = false;
    padDmaWasActive = false;
    padVigWasUbwc = false;
    padDmaWasUbwc = false;
    padVigWasExtFmt = false;
    padPipeCpMask = 0u;
    padUsedPipeMask = 0xfu;
    padUsedMrMask = 0u;
    padLayoutLatched = false;
    padLayoutQueued = false;
    padCustomMode = false;
    padDeepAsleep = false;
    padDsiAsleep = false;
    padDcsAsleep = false;
    ++padPanelDiag.reinit;
    padApplyBorderAndDim(padCurBg, padDimArgb, true);
    if (padDimArgb || (padCurBg & 0x00ffffffu)) padWrite(0x16018u, 0x3c0u);
    (void)padRestoreColor();
    padPeriodEst = {};
    padLastHwVblankAbs = 0;
    caiPhase={};
    return true;
}
__attribute__((minsize)) IOReturn padColdReset() {
    if (!padReady || !padQualified || padBlanked || padDcsAsleep || padChangingMode)
        return kIOReturnNotReady;
    padWaitForCapture();
    if (padWbArmed || padWbBusy) return kIOReturnBusy;
    if (padPending) {
        const uint64_t end = nowUs() + 2u * 1000000u / (padActivePanelHz ? padActivePanelHz : 120u) + 5000u;
        while (padPending && (padRead(0x360ac) == padFrame[0] || padRead(0x370ac) == padFrame[1]) && nowUs() < end)
            IOSleep(1);
        padLatch();
    }
    caiSetDisplayAsleep(true);
#if PAD_BACKLIGHT_PM
    (void)opd2404_backlight_power(false);
#endif
    if (!padBlankForSleep()) {
#if PAD_BACKLIGHT_PM
        (void)opd2404_backlight_power_restore(true);
#endif
        opd2404_gop_bump_wake_gen();
        caiSetDisplayAsleep(false);
        return kIOReturnBusy;
    }
    const bool slept = padPanelStandby(true);
    if (!slept) {
        if (padDpu && padDisplayBusLive()) {
            padWrite(0x36000u, 0u);
            padWrite(0x37000u, 0u);
            __asm__ volatile("dsb sy" ::: "memory");
            IOSleep(2);
            opd2404_dpu_dsi_power_off();
        }
        padDsiAsleep = true;
    }
    IOSleep(100);
    const bool woke = slept ? padPanelStandby(false) : padColdBringup(true);
    padBlanked = !woke;
#if PAD_BACKLIGHT_PM
    if (woke) (void)opd2404_backlight_power_restore(true);
#endif
    if (woke) {
        opd2404_gop_bump_wake_gen();
        caiSetDisplayAsleep(false);
        padArmVblank();
        kickSwapQueue();
    }
    return woke ? kIOReturnSuccess : kIOReturnIOError;
}
static __attribute__((minsize)) IOReturn padHzAction(OSObject *owner, void *arg0, void *operation, void *target, void *reply) {
    auto *self = static_cast<NativeLegacyDisplay *>(owner);
    const unsigned reqHz = static_cast<unsigned>(uintptr_t(arg0));
    if (uintptr_t(operation)==PadColdReset) return self->padColdReset();
    if (uintptr_t(operation)==PadSetHsic) return self->padSetHsic(reqHz);
    if (uintptr_t(operation)==PadSetDither) return self->padSetDither(reqHz);
    if (uintptr_t(operation)==PadSetIgc) return self->padSetIgc(reqHz);
    if (uintptr_t(operation)==PadSetGamut) return self->padSetGamut(reqHz);
    if (uintptr_t(operation)==PadReleaseDma45) return self->padReleaseDma45();
    if (uintptr_t(operation)==PadSetDim) return self->padSetDim(reqHz);
    if (uintptr_t(operation)==PadEndCapture) {
        self->padWbClosing=true;
        self->padWaitForCapture();
        return kIOReturnSuccess;
    }
    if (uintptr_t(operation)==PadCapture) return self->padWbCapture(reqHz,static_cast<PadWbTarget *>(target));
    if (uintptr_t(operation)==PadSetCabc) {
        if (self->padDcsAsleep || self->padChangingMode || self->padBlanked) return kIOReturnNotReady;
        return self->padSetCabc(reqHz);
    }
    if (reqHz == 0u) {
        if (!padTiming(self->padActivePanelHz)) {
            IOReturn status = self->padSwitchPanelHz(120);
            if (status != kIOReturnSuccess) return status;
        }
        const int aMode = (self->padActivePanelHz == 144u) ? 2 : 1;
        __atomic_store_n(&opd2404_panel_auto_hz, aMode, __ATOMIC_RELEASE);
        if (self->padAutoHzTimer && self->padActivePanelHz > 30u)
            self->padAutoHzTimer->setTimeoutMS(self->padActivePanelHz > 60u ? 500 : 1800);
        return kIOReturnSuccess;
    }
    if (reply && uintptr_t(operation)==PadSetRefresh) {
        auto &confirmed=*static_cast<unsigned *>(reply);
        const IOReturn want=self->padSwitchPanelHz(reqHz,true);
        if (want==kIOReturnSuccess) {
            confirmed=reqHz;
            UNIXNU_FIX_LOG("Stage-2","Refresh","request=%u confirmed=%u left_mHz=%u right_mHz=%u rc=0",
                reqHz,confirmed,padPanelDiag.measuredMilliHz[0],padPanelDiag.measuredMilliHz[1]);
        } else {
            const unsigned why=padPanelDiag.failure;
            // A half-written DCS command must not be mistaken for the old
            // mode, even when old and 60 Hz share the same select packets.
            const IOReturn safe=self->padSwitchPanelHz(60,true,true);
            if (safe==kIOReturnSuccess) confirmed=60;
            UNIXNU_FIX_FALLBACK("Stage-2","Refresh","panel",
                "request=%u rc=%x reason=%u target=60 rc60=%x confirmed=%u left_mHz=%u right_mHz=%u",
                reqHz,unsigned(want),why,unsigned(safe),confirmed,
                padPanelDiag.measuredMilliHz[0],padPanelDiag.measuredMilliHz[1]);
        }
        if (confirmed) __atomic_store_n(&opd2404_panel_auto_hz,0,__ATOMIC_RELEASE);
        return want;
    }
    const auto rc = self->padSwitchPanelHz(reqHz);
    if (rc == kIOReturnSuccess) __atomic_store_n(&opd2404_panel_auto_hz, 0, __ATOMIC_RELEASE);
    return rc;
}
__attribute__((minsize)) bool padInitialize() {
    if (padReady) return true;
    if (!padQualify()) return false;
    const uint64_t now = nowUs();
    if (now < padRetryAt) return false;
    padRetryAt = now + 500000;
    if (!padReserveTail()) return false;
    opd2404_flip_stats[0] = 20;
    auto *loop = getWorkLoop();
    padTimer = loop ? IOTimerEventSource::timerEventSource(this, &NativeLegacyDisplay::padPoll) : nullptr;
    if (!padTimer) return false;
    opd2404_flip_stats[0] = 21;
    if (loop->addEventSource(padTimer) != kIOReturnSuccess) {
        OSSafeReleaseNULL(padTimer);
        return false;
    }
    if (!fenceTimer) {
        fenceTimer = IOTimerEventSource::timerEventSource(this, &NativeLegacyDisplay::fenceFired);
        if (!fenceTimer || loop->addEventSource(fenceTimer) != kIOReturnSuccess) {
            OSSafeReleaseNULL(fenceTimer);
            loop->removeEventSource(padTimer);
            OSSafeReleaseNULL(padTimer);
            return false;
        }
    }
    padPackWorker = thread_call_allocate_with_priority(padFrameWorker, &padJob, THREAD_CALL_PRIORITY_HIGH);
    unsigned mode = 0;
    if (PE_get_default("opd2404-dpu-scanout", &mode, sizeof(mode)) && mode == 2 &&
        &native_ufs_dpu_map && &native_ufs_dpu_state && ((native_ufs_dpu_state & 0xffff0000u) == 0x80000000u)) {
        directPages = static_cast<uint64_t *>(IOMallocData(16384 * sizeof(uint64_t)));
        padUseSlots = directPages != nullptr;
    }
    padReady = true;
    opd2404_dpu_rm_register_release(&padRmReleaseDpCb);
    (void)opd2404_dpu_power_init();
    (void)opd2404_dpu_power_ref(OPD2404_DPU_CLIENT_INTERNAL, true);
    opd2404_dpu_dsi_capture_boot();
    (void)opd2404_dpu_vbif_init();
    for (unsigned i = 0; i < 4u; ++i)
        opd2404_dpu_setup_pipe_qos(i, false, false, true, true);
    unsigned cpuPresent = 0;
    unsigned overlap=1;
    PE_parse_boot_argn("cai-overlap",&overlap,sizeof(overlap));
    if(!overlap) __atomic_store_n(&opd2404_dpu_overlap_mode,0,__ATOMIC_RELAXED);
    padCommitDirect = PAD_DPU_COMMIT_ACTIVE &&
                      PE_parse_boot_argn("offline-legacy-cpu-present", &cpuPresent, sizeof(cpuPresent)) &&
                      cpuPresent == 1;
    padInitVblank(loop);
    padReadDscHandoff();
    padInitPanelMonitor(loop);
    unsigned target=0;
    if (PE_parse_boot_argn("vsync",&target,sizeof(target)) && target==144 &&
        padActivePanelHz==120 && opd2404_panel_mode[1]==120 && padHzGate) {
        IOReturn rc=padSelectTimingId(padTimingId(target));
        IOLog("cai-dsi: requested=%u selected=%u left=%u right=%u rc=%u\n",
              target,padActivePanelHz,padPanelDiag.measuredMilliHz[0],padPanelDiag.measuredMilliHz[1],unsigned(rc));
    }
    auto *stats = OSSerializer::forTarget(nullptr, padSerializeScanout);
    if (stats) {
        setProperty("CaihongScanout", stats);
        stats->release();
    }
#if PAD_DPU_COMMIT_ACTIVE
    if (padCommitDirect) {
        OSSharedPtr<OSSerializer> queue(OSSerializer::forTarget(nullptr, padSerializeSwapQueue), OSNoRetain);
        if (queue) setProperty("CaihongSwapQueue", queue.get());
        setProperty("CaihongPanelBarrier",1ULL,32);
        OSSharedPtr<OSSerializer> jobs(OSSerializer::forTarget(nullptr,caiSerializeJobPhases),OSNoRetain);
        if (jobs) setProperty("CaihongGpuJobs",jobs.get());
        OSSharedPtr<OSSerializer> frames(OSSerializer::forTarget(nullptr,r5SerializeFrames),OSNoRetain);
        if (frames) setProperty("CaihongFrameTrace",frames.get());
        OSSharedPtr<OSSerializer> blocks(OSSerializer::forTarget(nullptr,caiSerializeBlockCycles),OSNoRetain);
        if (blocks) setProperty("CaihongGpuBlockCycles",blocks.get());
        OSSharedPtr<OSSerializer> frameStats(OSSerializer::forTarget(nullptr,caiSerializeAllocation),OSNoRetain);
        if (frameStats) setProperty("CaihongFrameLayout",frameStats.get());
        OSSharedPtr<OSSerializer> clean(OSSerializer::forTarget(nullptr, padSerializeClean), OSNoRetain);
        if (clean) setProperty("CaihongScanoutClean", clean.get());
        OSSharedPtr<OSSerializer> ubwc(OSSerializer::forTarget(nullptr, padSerializeUbwc), OSNoRetain);
        if (ubwc) setProperty("CaihongUbwc", ubwc.get());
    }
#endif
    opd2404_flip_stats[0] = 4;
    return true;
}
static void padPackRow(uint8_t *dest, const uint32_t *source) {
    // Eight little-endian BGRX pixels fill three 64-bit WC stores. The
    // secondary base and each row are 8-byte aligned. Never read the scanout.
    static_assert(padWidth % 8 == 0 && padPitch % 8 == 0 && padTail % 8 == 0, "packed scanout alignment");
    auto *out = reinterpret_cast<uint64_t *>(dest);
    constexpr uint64_t rgb = 0x00ffffff;
    for (unsigned x = 0; x < padWidth; x += 8) {
        const uint64_t a = source[x], b = source[x + 1], c = source[x + 2], d = source[x + 3];
        const uint64_t e = source[x + 4], f = source[x + 5], g = source[x + 6], h = source[x + 7];
        *out++ = (a & rgb) | ((b & rgb) << 24) | (c << 48);
        *out++ = ((c & rgb) >> 16) | ((d & rgb) << 8) | ((e & rgb) << 32) | (f << 56);
        *out++ = ((f & rgb) >> 8) | ((g & rgb) << 16) | (h << 40);
    }
}
static void padPackRows(const PadPackJob &job, unsigned first, unsigned end) {
    for (unsigned y = first; y < end; ++y) {
        const auto *row = reinterpret_cast<const uint32_t *>(job.source + job.stride * y);
        auto *base = reinterpret_cast<uint8_t *>(job.chunks[y / padChunkRows]);
        padPackRow(base + (y % padChunkRows) * padPitch, row);
    }
}
static constexpr unsigned padSplitRow = (padChunks / 2) * padChunkRows;
struct PadScanoutCleanRange {
    uintptr_t address;
    unsigned bytes, next, workerChunks;
    bool shared;
};
// Each 2 MiB boundary is a native-page boundary. The first and final ranges
// are clipped to the retained mapping. Both participants finish their clean
// to PoC before this workloop allows the DPU to read the frame.
static unsigned padDrainScanoutRanges(PadScanoutCleanRange &job) {
    constexpr uintptr_t grain = 2u << 20;
    constexpr uintptr_t pageMask = 16383;
    const uintptr_t base = job.address & ~pageMask;
    const uintptr_t end = job.address + job.bytes;
    unsigned completed = 0;
    for (;;) {
        const unsigned index = __atomic_fetch_add(&job.next, 1u, __ATOMIC_RELAXED);
        const uintptr_t start = index ? base + index * grain : job.address;
        if (start >= end) return completed;
        const uintptr_t limit = base + (index + 1) * grain;
        opd2404_clean_scanout(start, static_cast<unsigned>((limit < end ? limit : end) - start));
        ++completed;
    }
}
#if PAD_DPU_COMMIT_ACTIVE
static __attribute__((minsize)) bool padSerializeClean(void *, void *, OSSerialize *serializer) {
    const auto get = [](uint64_t *p) { return __atomic_load_n(p, __ATOMIC_RELAXED); };
    const struct { const char *name; uint64_t value; } fields[] = {
        {"FixedFrames", get(&opd2404_clean_frames[0])}, {"FixedNS", get(&opd2404_clean_ns[0])},
        {"SharedFrames", get(&opd2404_clean_frames[1])}, {"SharedNS", get(&opd2404_clean_ns[1])},
        {"WorkerChunks", get(&opd2404_clean_worker_chunks)}, {"TotalChunks", get(&opd2404_clean_total_chunks)},
        {"SkippedGpuFrames", get(&opd2404_clean_skipped_gpu)},
        {"SkippedUncachedFrames", get(&opd2404_clean_skipped_uncached)},
        {"LastDirectAttr", get(&opd2404_direct_page_attr)}
    };
    OSSharedPtr<OSDictionary> data(OSDictionary::withCapacity(9), OSNoRetain);
    if (!data) return false;
    for (const auto &field : fields) {
        OSSharedPtr<OSNumber> n(OSNumber::withNumber(field.value, 64), OSNoRetain);
        if (!n || !data->setObject(field.name, n.get())) return false;
    }
    return data->serialize(serializer);
}
static __attribute__((minsize)) bool padSerializeUbwc(void *, void *, OSSerialize *serializer) {
    const struct { const char *name; uint64_t value; } fields[] = {
        {"Ready", opd2404_dpu_ubwc_ready() ? 1ULL : 0ULL},
        {"ScanoutMode", static_cast<uint64_t>(__atomic_load_n(&opd2404_dpu_ubwc_scanout, __ATOMIC_RELAXED))},
        {"Flips", __atomic_load_n(&opd2404_dpu_ubwc_flips, __ATOMIC_RELAXED)},
        {"Decoder", padUbwcDiag.decoder},
        {"Boot0", padUbwcDiag.boot[0]},
        {"Boot1", padUbwcDiag.boot[1]},
        {"Boot2", padUbwcDiag.boot[2]},
        {"Configured", padUbwcDiag.configured},
        {"Rejected", padUbwcDiag.rejected},
        {"Armed", __atomic_load_n(&padPlaneUse.armed, __ATOMIC_RELAXED)},
        {"Linear", __atomic_load_n(&padPlaneUse.linear, __ATOMIC_RELAXED)},
        {"OnScreen", __atomic_load_n(&padPlaneUse.onScreen, __ATOMIC_RELAXED)}
    };
    OSSharedPtr<OSDictionary> data(OSDictionary::withCapacity(12), OSNoRetain);
    if (!data) return false;
    for (const auto &field : fields) {
        OSSharedPtr<OSNumber> n(OSNumber::withNumber(field.value, 64), OSNoRetain);
        if (!n || !data->setObject(field.name, n.get())) return false;
    }
    return data->serialize(serializer);
}
#endif
static void padFrameWorker(thread_call_param_t context, thread_call_param_t directRange) {
    if (directRange) {
        auto &tail = *static_cast<PadScanoutCleanRange *>(directRange);
        if (tail.shared) tail.workerChunks = padDrainScanoutRanges(tail);
        else opd2404_clean_scanout(tail.address, tail.bytes);
        return;
    }
    const auto &job = *static_cast<const PadPackJob *>(context);
    padPackRows(job, padSplitRow, padHeight);
    // Complete this CPU's write-combined stores before the workloop latches the frame.
    __asm__ volatile("dsb st" ::: "memory");
}
void padCleanDirectScanout(const OriginalLegacySwapRequest *request, int slot, uint64_t physical,
                           uintptr_t address, unsigned bytes, uint64_t fullViewLen) {
    // A zero view length marks an already bounded range. Preserve the
    // relative order of the live policy reads and both sets of MMIO samples.
    const bool mayExtend = fullViewLen > bytes && __atomic_load_n(&opd2404_dpu_ubwc_scanout, __ATOMIC_RELAXED) != 0;
#if PAD_DPU_COMMIT_ACTIVE
    const bool uncached = slot >= 0 && unsigned(slot) < sizeof(padSlotUncached) / sizeof(padSlotUncached[0]) && padSlotUncached[slot];
#else
    constexpr bool uncached = false;
#endif
    if (!uncached && mayExtend)
        bytes = padDirectCleanBytes(physical, fullViewLen, bytes);
    const unsigned before[] = {padRead(0x360ac), padRead(0x370ac)};
    if (request == padMeasuredSwap && padSawReadyFence && padMissStage == CleaningToProgram &&
        (before[0] != padLastCounter[0] || before[1] != padLastCounter[1]))
        padMissStage = PreparingSurface;
#if PAD_DPU_COMMIT_ACTIVE
    if (__atomic_load_n(&opd2404_dpu_skip_gpu_clean, __ATOMIC_RELAXED)) {
        if (uncached || (&opd2404_consume_gpu_cleaned_import && opd2404_consume_gpu_cleaned_import(physical, bytes))) {
            __asm__ volatile("dsb sy" ::: "memory");
            __atomic_fetch_add(uncached ? &opd2404_clean_skipped_uncached : &opd2404_clean_skipped_gpu, uint64_t(1), __ATOMIC_RELAXED);
            if (padRead(0x360ac) != before[0] || padRead(0x370ac) != before[1])
                __atomic_fetch_add(&opd2404_scanout_clean_frames[2], 1u, __ATOMIC_RELAXED);
            return;
        }
    }
#else
    (void)slot; (void)physical;
#endif
    // An uncached slot still requires the full clean if skipping is disabled.
    if (uncached && mayExtend)
        bytes = padDirectCleanBytes(physical, fullViewLen, bytes);
    // The validated pitched BGRA view stays retained until both ranges reach
    // PoC. Split at a native page boundary so no cache line has two owners.
    const uintptr_t midpoint = (address + bytes / 2) & ~uintptr_t(16383);
    bool onWorker = false;
#if PAD_DPU_COMMIT_ACTIVE
    const uint64_t start = mach_absolute_time();
    const bool shared = padPackWorker &&
        (__atomic_load_n(&opd2404_dpu_shared_clean, __ATOMIC_RELAXED) || bytes >= (4u << 20));
    if (shared) {
        PadScanoutCleanRange job{address, bytes, 0, 0, true};
        thread_call_enter1(padPackWorker, &job);
        const unsigned local = padDrainScanoutRanges(job);
        thread_call_cancel_wait(padPackWorker);
        onWorker = job.workerChunks != 0;
        __atomic_fetch_add(&opd2404_clean_worker_chunks, uint64_t(job.workerChunks), __ATOMIC_RELAXED);
        __atomic_fetch_add(&opd2404_clean_total_chunks, uint64_t(job.workerChunks + local), __ATOMIC_RELAXED);
    } else
#endif
    if (padPackWorker && midpoint > address && midpoint - address < bytes) {
        const unsigned first = static_cast<unsigned>(midpoint - address);
        PadScanoutCleanRange tail{midpoint, bytes - first, 0, 0, false};
        thread_call_enter1(padPackWorker, &tail);
        opd2404_clean_scanout(address, first);
        // The pack and direct paths run under the same gate. A canceled tail
        // is ours to finish. Otherwise the worker has completed its barrier.
        if (thread_call_cancel_wait(padPackWorker))
            opd2404_clean_scanout(tail.address, tail.bytes);
        else onWorker = true;
    } else opd2404_clean_scanout(address, bytes);
#if PAD_DPU_COMMIT_ACTIVE
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time() - start, &ns);
    __atomic_fetch_add(&opd2404_clean_ns[shared], ns, __ATOMIC_RELAXED);
    __atomic_fetch_add(&opd2404_clean_frames[shared], uint64_t(1), __ATOMIC_RELAXED);
#endif
    __atomic_fetch_add(&opd2404_scanout_clean_frames[onWorker ? 0 : 1], 1u, __ATOMIC_RELAXED);
    if (padRead(0x360ac) != before[0] || padRead(0x370ac) != before[1])
        __atomic_fetch_add(&opd2404_scanout_clean_frames[2], 1u, __ATOMIC_RELAXED);
}
void padPackFrame(const uint8_t *source, uint64_t stride) {
    padJob = {source, stride, padChunkBase};
    if (padPackWorker) thread_call_enter(padPackWorker);
    padPackRows(padJob, 0, padSplitRow);
    // Cancel a still-queued job and finish inline. For a running job this
    // waits for its stores before either the source mapping or job goes away.
    if (!padPackWorker || thread_call_cancel_wait(padPackWorker)) {
        padPackRows(padJob, padSplitRow, padHeight);
        __atomic_fetch_add(&opd2404_pack_workers[1], 1u, __ATOMIC_RELAXED);
    } else {
        __atomic_fetch_add(&opd2404_pack_workers[0], 1u, __ATOMIC_RELAXED);
    }
    padJob = {};
}
bool padDraw(const uint8_t *source, uint64_t stride, uint64_t length, bool half) {
    if (padBlanked) return true;  // Both hardware targets were cleared on display sleep.
    const bool packed = !padTailShown;
    auto *boot = reinterpret_cast<uint8_t *>(bootMapping->getVirtualAddress());
    const unsigned pitch = packed ? padPitch : 12000;
    if (!source) {
        if (packed) {
            for (unsigned i = 0; i < padChunks; ++i)
                bzero(reinterpret_cast<void *>(padChunkBase[i]), padBacking[i]->getLength());
        } else return native_legacy_fill_pixels(boot, pitch * padHeight, pitch, padWidth, padHeight, 0xff000000u);
        return true;
    }
    const unsigned rowBytes = padWidth * (half ? 8 : 4);
    if (length < rowBytes || stride < rowBytes || stride > (length - rowBytes) / (padHeight - 1) ||
        (reinterpret_cast<uintptr_t>(source) & 3) || (stride & 3)) return false;
    if (!packed && !half && stride == pitch) { memcpy(boot, source, pitch * padHeight); return true; }
    if (packed && !half) { padPackFrame(source, stride); return true; }
    if (packed && half && !padHalfRow)
        padHalfRow = static_cast<uint32_t *>(IOMallocData(12000));
    if (packed && half && !padHalfRow) return false;
    for (unsigned y = 0; y < padHeight; ++y) {
        const auto *row = source + stride * y;
        auto *out = packed ? reinterpret_cast<uint8_t *>(padChunkBase[y / padChunkRows]) + (y % padChunkRows) * pitch :
                             boot + pitch * y;
        if (half) {
            auto *converted = packed ? padHalfRow : reinterpret_cast<uint32_t *>(out);
            if (!convertHalfRows(converted, 12000, 12000, row, rowBytes, rowBytes, padWidth, 1)) return false;
            if (packed) padPackRow(out, converted);
        } else memcpy(out, row, 12000);
    }
    return true;
}
__attribute__((minsize)) bool padBlankForSleep() {
    padWaitForCapture();
    if (!padInitialize()) return false;
    if (padBlanked) return true;
    if (padWbArmed && (!padDisplayBusLive() || !padWbDrain())) return false;
    // Both targets remain owned by this display. A previously scheduled latch
    // can still occur while macOS finishes the sleep transition.
    for (unsigned i = 0; i < padChunks; ++i)
        bzero(reinterpret_cast<void *>(padChunkBase[i]), padBacking[i]->getLength());
    auto *boot = reinterpret_cast<uint8_t *>(bootMapping->getVirtualAddress());
    if (!native_legacy_fill_pixels(boot, 12000 * padHeight, 12000, padWidth, padHeight, 0xff000000u))
        return false;
    __asm__ volatile("dsb sy" ::: "memory");
    if (shownSlot >= 0 || pendingSlot >= 0 || padShownSlot1 >= 0 || padPendingSlot1 >= 0 || padCustomMode) {
        // A power request can arrive between a direct submit and its latch.
        // The replacement is the cleared firmware frame. Keep all surface
        // references until the pipes have latched the replacement.
        padProgram(false);
        if (!padWaitBootLatch()) return false;
        padWatchLatch(true);
        pendingSlot = shownSlot = -1;
        padPendingSlot1 = padShownSlot1 = -1;
        padDropExtraLayers();
        padNextTail = padTailShown = false;
        padCurActive[0] = padCurActive[1] = false;
        padNextActive[0] = padNextActive[1] = false;
        padCurFormat[0] = padCurFormat[1] = padNextFormat[0] = padNextFormat[1] = 0u;
        padCurTransfer[0] = padCurTransfer[1] = padNextTransfer[0] = padNextTransfer[1] = 0u;
        padSyncValidatedState();
        OSSafeReleaseNULL(padShownView);
        OSSafeReleaseNULL(padNextView);
        OSSafeReleaseNULL(padShownView1);
        OSSafeReleaseNULL(padNextView1);
        opd2404_scanout_latched(nullptr, 0, 0);
    }
    padBlanked = true;
    caiPhase={};
    padArmVblank();
    return true;
}
__attribute__((minsize)) void padInitDmaPipes() {
    if (padDmaInited) return;
    const unsigned vig0 = padPipe(0);
    const uint32_t fetchCfg = padRead(vig0 + 0x48);
    const uint32_t dangerLut = padRead(vig0 + 0x60);
    const uint32_t safeLut = padRead(vig0 + 0x64);
    const uint32_t qosCtrl = padRead(vig0 + 0x6c);
    const uint32_t creq0 = padRead(vig0 + 0x74);
    const uint32_t creq1 = padRead(vig0 + 0x78);
    const uint32_t cdpCntl = padRead(vig0 + 0x134);
    const uint32_t clkCtrl = padRead(vig0 + 0x330);
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned d = padDma(i);
        padWrite(d + 0x28, 0u);
        padWrite(d + 0x3c, 0u);
        padWrite(d + 0x40, 0u);
        padWrite(d + 0x44, 0u);
        padWrite(d + 0x48, fetchCfg);
        padWrite(d + 0x60, dangerLut);
        padWrite(d + 0x64, safeLut);
        padWrite(d + 0x6c, qosCtrl);
        padWrite(d + 0x74, creq0);
        padWrite(d + 0x78, creq1);
        padWrite(d + 0xb4, 0u);
        padWrite(d + 0x134, cdpCntl);
        padWrite(d + 0x170, 0u);
        padWrite(d + 0x330, clkCtrl);
        const unsigned lm = padLm(i);
        padWrite(lm + 0x08, 0u);
        padWrite(lm + 0x10, 0u);
        // LM stages 4..10 (CTL stages 6..12, +0x80..+0x110): premultiplied BGRA alpha-over.
        // const_alpha: fg=0xff (bits 23:16), bg=0x00 (bits 7:0).
        // blend_op: FG_ALPHA_FG_CONST(0<<0) | BG_ALPHA_FG_PIXEL(2<<8) | BG_INV_ALPHA(1<<10) = 0x600.
        for (unsigned st = 4u; st < 11u; ++st) {
            const unsigned bo = lm + 0x20u + st * 0x18u;
            padWrite(bo + 0x04u, 0x00ff0000u);
            padWrite(bo + 0x00u, 0x00000600u);
        }
        opd2404_dpu_setup_pipe_qos(4u + i, false, false, true, true);
    }
    padDmaInited = true;
}
__attribute__((minsize)) void padInitDma45() {
    if (padDma45Inited || opd2404_dpu_rm_dp_active()) return;
    const unsigned vig0 = padPipe(0);
    const uint32_t fetchCfg = padRead(vig0 + 0x48);
    const uint32_t clkCtrl = padRead(vig0 + 0x330);
    for (unsigned i = 4u; i < 6u; ++i) {
        const unsigned d = padDma(i);
        padWrite(d + 0x28, 0u);
        padWrite(d + 0x3c, 0u);
        padWrite(d + 0x40, 0u);
        padWrite(d + 0x44, 0u);
        padWrite(d + 0x48, fetchCfg);
        padWrite(d + 0xb4, 0u);
        padWrite(d + 0x170, 0u);
        padWrite(d + 0x330, clkCtrl);
        opd2404_dpu_setup_pipe_qos(4u + i, false, false, true, true);
    }
    padDma45Inited = true;
}
bool padApplyBorderAndDim(uint32_t bgArgb, uint32_t dimArgb, bool force) {
    bool wrote = false;
    if (force || bgArgb != padAppliedBg) {
        uint32_t c0 = 0u, c1 = 0u;
        pad_dpu::rm::packBorderColor(bgArgb, c0, c1);
        for (unsigned i = 0; i < 4u; ++i) {
            const unsigned lm = padLm(i);
            padWrite(lm + 0x08u, c0);
            padWrite(lm + 0x10u, c1);
        }
        padAppliedBg = bgArgb;
        padDpuPerf.bgArgb = bgArgb;
        wrote = true;
    }
    if (force || dimArgb != padDpuPerf.dimArgb) {
        uint32_t c0 = 0u, c1 = 0u, alpha = 0u;
        pad_dpu::rm::packDimColor(dimArgb, c0, c1, alpha);
        const uint32_t sz = (padHeight << 16) | 750u;
        for (unsigned i = 0; i < 4u; ++i) {
            // Stage 8 (CTL stage 10, LM_BLEND8 @ +0xe0): reserved above 4 active SSPP layers (5..8).
            const unsigned bo = padLm(i) + 0x20u + 8u * 0x18u;
            if (alpha) {
                padWrite(bo + 0x08u, c0);
                padWrite(bo + 0x0cu, c1);
                padWrite(bo + 0x10u, sz);
                padWrite(bo + 0x14u, 0u);
                padWrite(bo + 0x00u, 1u << 16); // enable FG color fill, const FG/BG alpha
                padWrite(bo + 0x04u, (alpha << 16) | (0xffu - alpha));
            } else {
                padWrite(bo + 0x00u, 0x00000600u);
                padWrite(bo + 0x04u, 0x00ff0000u);
            }
        }
        padDpuPerf.dimArgb = dimArgb;
        wrote = true;
    }
    return wrote;
}
IOReturn padSetDim(uint32_t argb) {
    if (!padDpu || !padQualified || !padDisplayBusLive()) return kIOReturnNotReady;
    padDimArgb = argb;
    if (padApplyBorderAndDim(padCurBg, padDimArgb, true)) {
        __asm__ volatile("dsb sy" ::: "memory");
        padWrite(0x16018u, 0x3c0u);
        __asm__ volatile("dsb sy" ::: "memory");
    }
    return kIOReturnSuccess;
}
IOReturn padReleaseDma45() {
    padDma45Inited = false;
    padLayoutLatched = padLayoutQueued = false;
    if (!(padUsedPipeMask & 0x300u) || !padDpu || !padDisplayBusLive()) {
        padUsedPipeMask &= ~0x300u;
        padUsedMrMask &= ~0x300u;
        padPipeCpMask &= ~0x300u;
        return kIOReturnSuccess;
    }
    for (unsigned i = 0; i < 4u; ++i) padWrite(0x160b8u + i * 4u, 0u);
    padWrite(0x160fcu, padRead(0x160fcu) & ~0x30u);
    const uint32_t mask = (1u << 13) | (1u << 14) | (1u << 17) | 0x3c0u;
    __asm__ volatile("dsb sy" ::: "memory");
    padWrite(0x16018u, mask);
    __asm__ volatile("dsb sy" ::: "memory");
    for (unsigned t = 0; t < 35u; ++t) {
        if (!(padRead(0x16018u) & ((1u << 13) | (1u << 14)))) break;
        IOSleep(1);
    }
    padUsedPipeMask &= ~0x300u;
    padUsedMrMask &= ~0x300u;
    padPipeCpMask &= ~0x300u;
    padCurPlan = {};
    padDpuCount(padDpuPerf.rmReleases);
    return kIOReturnSuccess;
}
uint32_t padPairX0(unsigned i) const {
    return (padVig1OutXy == 750u) ? ((i < 2u) ? 0u : 1500u) : (i * 750u);
}
unsigned padDirectCleanBytes(uint64_t physical, uint64_t viewLen, unsigned linearBytes) const {
    uint32_t totalBytes = 0;
    if (&opd2404_query_ubwc_surface &&
        opd2404_query_ubwc_surface(physical, &totalBytes, nullptr, nullptr, nullptr) &&
        totalBytes > linearBytes && uint64_t(totalBytes) <= viewLen) {
        return totalBytes;
    }
    return linearBytes;
}
PadUbwcScanInfo padQuerySlotUbwc(int slot, unsigned stride, const PadScanGeom &g) const {
    PadUbwcScanInfo info{};
    if (slot < 0 || slot >= int(kDirectSlots) || !opd2404_dpu_ubwc_ready()) return info;
    const PadUbwcScanInfo &su = padSlotUbwc[slot];
    const bool pitchOk = padSlotCompMem[slot] ? (stride <= su.pixelPitch) : (stride == su.pixelPitch);
    if (!su.active || !pitchOk ||
        !pad_dpu::ubwcCovers(su.totalBytes,su.pixelOffset,su.pixelPitch,su.flagPitch,
                             uint64_t(g.sx)+g.sw,uint64_t(g.sy)+g.sh))
        return info;
    return su;
}
void padClearPipeErrors(unsigned p, bool vig, unsigned idx) {
    // The status is sticky until W1C. Preserve evidence from every
    // programmed pipe, including faults between userspace samples.
    if (vig ? padVigWasUbwc : padDmaWasUbwc) {
        const uint32_t data=padRead(p+0x138), meta=padRead(p+0x12c);
        padDpuCount(padDpuPerf.ubwcSamples);
        if (data) { padDpuCount(padDpuPerf.ubwcDataErrors); padDpuPerf.ubwcLastData=data; }
        if (meta) { padDpuCount(padDpuPerf.ubwcMetaErrors); padDpuPerf.ubwcLastMeta=meta; }
        if (data || meta) padDpuPerf.ubwcErrorPipes |= 1u<<(idx+(vig ? 0 : 4));
        if (meta) padWrite(p+0x12c,1u<<31);
    }
    padWrite(p+0x138,1u<<31);
}
static uint8_t padReadTransfer(OSObject *surface, uint32_t fourcc) {
    if (!surface || fourcc == 0x42475241u || fourcc == 0x26424741u)
        return static_cast<uint8_t>(pad_dpu::Transfer::Sdr);
    uint8_t tr = (fourcc == 0x52476841u && halfOfferFormat() != NGP_RGBA16F_ENCODED)
        ? static_cast<uint8_t>(pad_dpu::Transfer::Linear)
        : static_cast<uint8_t>(pad_dpu::Transfer::Sdr);
    return tr;
}
void padProgramPipeSurface(unsigned p, bool isVig, unsigned idx, uint32_t addr, unsigned stride,
                           uint32_t bgraPat, const PadUbwcScanInfo &u, bool resetUbwc,
                           bool scaled=false, uint32_t fourcc=0u, uint8_t transfer=0u, uint8_t flip=0u) {
    const uint32_t flipBits = ((flip & 1u) ? (1u << 13) : 0u) | ((flip & 2u) ? (1u << 14) : 0u);
    const uint32_t baseOp = ((isVig && idx < 4u) ? padOpModeSaved[idx] : 0u) | (1u << 31) | flipBits;
    const uint32_t cpBit = 1u << (isVig ? idx : (4u + idx));
    if (u.active) {
        padWrite(p + 0x14, addr + u.pixelOffset);
        padWrite(p + 0x18, 0u);
        padWrite(p + 0x1c, addr);
        padWrite(p + 0x20, 0u);
        padWrite(p + 0x24, u.pixelPitch);
        padWrite(p + 0x28, u.flagPitch);
        padWrite(p + 0x30, padFormat | (2u << 30));
        padWrite(p + 0x34, 0x03010002u);
        padWrite(p + 0x38, baseOp | (1u << 0));
        const bool stats=isVig && scaled;
        if (stats) padWrite(p + 0x7c,0);
        padWrite(p + 0x44, 0x40000000u | (stats ? 1u<<24 : 0));
        padWrite(p + 0x48, padUbwcFetch);
        if (padPipeCpMask & cpBit) {
            padWrite(p + 0x200u, 0u);
            padWrite(p + 0x700u, 0u);
            padPipeCpMask &= ~cpBit;
        }
        padClearPipeErrors(p,isVig,idx);
    } else {
        pad_dpu::PixelFormat pf{padFormat, bgraPat, 4u, false, false, false};
        if (fourcc && fourcc != 0x42475241u && fourcc != 0x26424741u)
            (void)pad_dpu::decodePixelFormat(fourcc, 0u, padFormat, padPattern, pf);
        padWrite(p + 0x14, addr);
        padWrite(p + 0x24, stride);
        padWrite(p + 0x30, pf.srcFormat);
        caiProgrammed(fourcc,stride,isVig,idx);
        padWrite(p + 0x34, pf.unpackPattern);
        // v520: Always reset SRC_OP_MODE (0x38) on linear path so BGRA never inherits stale flip bits.
        padWrite(p + 0x38, baseOp);
        if (resetUbwc || pf.is10Bit || pf.isFp16 || flipBits) {
            padWrite(p + 0x18, 0u);
            padWrite(p + 0x1c, 0u);
            padWrite(p + 0x20, 0u);
            padWrite(p + 0x28, 0u);
            padWrite(p + 0x44, 0u);
            const uint32_t fCfg = (idx < 4u && padFetchCfgSaved[idx]) ? padFetchCfgSaved[idx] : 0x000c0087u;
            padWrite(p + 0x48, fCfg);
            if (resetUbwc) padClearPipeErrors(p,isVig,idx);
        }
        const auto tr = static_cast<pad_dpu::Transfer>(transfer);
        const uint32_t fp16 = pf.isFp16 ? pad_dpu::fp16OpMode(tr, pad_dpu::Transfer::Sdr) : 0u;
        const uint32_t ucsc = (!pf.isFp16) ? pad_dpu::ucscOpMode(tr, pad_dpu::Transfer::Sdr) : 0u;
        if (fp16 || ucsc || (padPipeCpMask & cpBit)) {
            padWrite(p + 0x200u, fp16);
            padWrite(p + 0x700u, ucsc);
            if (fp16 || ucsc) padPipeCpMask |= cpBit;
            else padPipeCpMask &= ~cpBit;
        }
    }
    opd2404_dpu_setup_pipe_qos(isVig ? idx : (4u + idx), u.active, scaled, true, true);
}
static inline uint8_t caiFacing(unsigned mask,bool full,bool video,uint32_t fmt,
                                uint8_t logical,bool turned,bool mounted=false) {
    // v519: Unify Portrait (cai_turn_legacy), Landscape Direct, Boot Logo, Overlays, and
    // Apple Pencil to physical DPU flip == logical (0) — eliminates the 180-deg pre-rotation flip!
    (void)mask; (void)full; (void)video; (void)fmt; (void)turned; (void)mounted;
    return logical;
}
// Capture a bounded history of layer programming around a layout change.
// No frame contents, pointers, allocation handles, contact IDs or coordinates.
struct CaiLayoutHistory {
    unsigned enabled=0, records=0, commits=0, prior=0, last=0, more=0, pending=0;
    static unsigned pack(unsigned mask, bool full, bool rgba, bool video, bool reuse,
                         unsigned logical, unsigned applied, bool portrait,
                         bool linear, bool boot, bool panel, bool shown) {
        return (logical&3u) | ((applied&3u)<<2) | ((mask&15u)<<4) |
            (unsigned(full)<<8) | (unsigned(rgba)<<9) | (unsigned(video)<<10) |
            (unsigned(reuse)<<11) | (unsigned(portrait)<<12) | (unsigned(linear)<<13) |
            (unsigned(boot)<<14) | (unsigned(panel)<<15) | (unsigned(shown)<<16);
    }
    void commit(bool canceled,bool switched) {
        const auto current=pending;
        pending=0;
        if(enabled!=1 || canceled || !current || records>=48) return;
        ++commits;
        if(switched) more=3;
        if(more) {
            IOLog("cai-layout: seq=%u prev2=%u prev=%u now=%u edge=%u\n",
                  commits,prior,last,current,unsigned(switched));
            --more;
            ++records;
        }
        prior=last;
        last=current;
    }
} caiLayout;
bool caiNextMounted=false;
bool caiShownMounted=false;
bool caiNextTurn=false;
bool caiShownTurn=false;
bool caiNextBoot=false;
bool caiShownBoot=false;
bool caiNextDirect=false;
bool caiHasOwner=false;
bool caiNextPanel=false;

void caiArmPanel(bool full,uint32_t format,unsigned stride,bool overlay=false) {
    caiNextPanel=full && padNextView && pendingSlot>=0 && pendingSlot<int(kDirectSlots) && cai_panel::isPanelFormat(format,stride);
    caiNextMounted=false;
    caiNextTurn=false;
    caiNextBoot=false;
    caiNextDirect=false;
    if(!caiNextPanel) return;
    auto &slot=directSlots[pendingSlot];
    if(!slot.surface) {caiNextPanel=false;return;}
    // LegacyDisplaySupport27 returns IOMemoryDescriptor::getLength(), which
    // can include the rest of the 16K page. Do not use it as the user size.
    const uint64_t span=cai_panel::spanFor(stride);
    const uint64_t rounded=(span+16383ULL)&~16383ULL;
    const uint64_t mapped=padNextView->getLength();
    const uint64_t desc=native_legacy_surface_allocation(slot.surface);
    const bool fits=span && mapped>=span && (desc==span || desc==rounded);
    if(fits) {
        void *base=reinterpret_cast<void *>(padNextView->getVirtualAddress());
        auto *word=cai_panel::word(base,span,stride);
        const auto tag=cai_panel::read(word);
        caiNextMounted=cai_panel::mounted(tag);
        caiNextTurn=cai_panel::turned(tag);
        // The 24A446 boot renderer imports a direct CA surface too. In this
        // portrait profile only a *latched* turned frame ends logo scanout.
        // A later direct surface is a real switch back to landscape.
        caiNextDirect=tag==cai_panel::direct;
        if(caiNextDirect && caiHasOwner) caiNextMounted=true;
        if(!tag && word && caiHasOwner) {
            caiNextMounted=true;
            caiNextTurn=caiShownTurn;
        }
        caiNextBoot=word && (!tag || caiNextDirect) && !caiHasOwner;
    } else if (caiHasOwner) {
        // v516: Untrailered full-panel transition frames ALWAYS keep the mounted scan orientation
        // once backboardd owns the display (prevents 180-deg flip during rotation transitions).
        caiNextMounted=true;
        caiNextTurn=caiShownTurn;
    }
    // v516: Keep mounted scan orientation when overlays (AssistiveTouch / rotation HUD) appear,
    // even if a preceding transient frame was !caiNextPanel.
    if(overlay && !caiNextMounted) {
        if(caiHasOwner) {
            caiNextMounted=true;
            caiNextTurn=caiShownTurn;
        } else {
            caiNextPanel=caiNextTurn=caiNextDirect=caiNextBoot=false;
            return;
        }
    }
}
void padProgramLayerState(const bool *active, const uint32_t *addr, const unsigned *stride,
                      const PadScanGeom *geom, const PadUbwcScanInfo *ubwc,
                      const pad_dpu::Video *video, const pad_dpu::rm::Plan &route, bool reuse,
                      const uint32_t *fmt = nullptr, const uint8_t *tr = nullptr,
                      const uint8_t *flip = nullptr, uint32_t bg = 0u) {
    const uint32_t bgraPat = (3u << 24) | (padPattern & 0xffffffu);
    const unsigned count = __builtin_popcount(route.activeMask);
    if (!reuse) {
        bool anyScaled = false;
        for (unsigned l = 0; l < kPadLayers; ++l)
            if (active[l] && geom[l].scaled()) { anyScaled = true; break; }
        const bool dpActive = (opd2404_dpu_power_refmask() & OPD2404_DPU_CLIENT_DP) != 0u;
        opd2404_dpu_update_perf(padActivePanelHz ? padActivePanelHz : 120u,
                                count ? count : 1u, anyScaled, padWbBusy || padWbArmed,
                                dpActive, padAnyUnderrun());
    }
    padDpuCount(padDpuPerf.layers[count]);
    const uint8_t logical=flip ? flip[0] : 0u;
    // Cursor-only changes keep the already latched base layer. A queued
    // change must instead use the metadata of its incoming panel.
    const bool mounted=caiNextPanel?caiNextMounted:
        (caiHasOwner || (!padPending && shownSlot>=0 && shownSlot<int(kDirectSlots) && caiShownMounted &&
         (route.activeMask&1u) && addr[0]==directSlots[shownSlot].iova));
    uint8_t facing[kPadLayers]={caiFacing(route.activeMask,geom[0]==padFullGeom,
                                          video[0].enabled(),fmt ? fmt[0] : 0u,logical,caiNextTurn || caiNextBoot,mounted)};
    if(facing[0]!=logical) {
        if(flip) for(unsigned l=1;l<kPadLayers;++l) facing[l]=flip[l];
        flip=facing;
    }
    if(caiLayout.enabled==1 && padPending && caiLayout.records<48)
        caiLayout.pending=1u<<16 | logical | (unsigned(facing[0])<<2) |
            ((route.activeMask&15u)<<4) | (unsigned(caiNextMounted)<<8) |
            (unsigned(caiNextTurn)<<12) | (unsigned(caiNextDirect)<<13);
    const bool simpleFull = route.activeMask == 1 && geom[0] == padFullGeom && !video[0].enabled() &&
                            (!flip || !(flip[0] & 3u));
    const bool two = count == 2;
    bool anyFlip = false;
    for (unsigned l = 0; l < kPadLayers; ++l) {
        if (!active[l]) continue;
        if (flip && (flip[l] & 3u)) anyFlip = true;
        if (geom[l].scaled()) padDpuCount(padDpuPerf.scaled);
        if (video[l].enabled()) {
            padDpuCount(video[l].ten ? padDpuPerf.video10 : padDpuPerf.video8);
            padDpuPerf.csc = video[l].matrix;
            if (video[l].transfer == uint8_t(pad_dpu::Transfer::Pq) ||
                video[l].transfer == uint8_t(pad_dpu::Transfer::Hlg)) padDpuCount(padDpuPerf.fmtHdr);
        } else if (fmt) {
            if (fmt[l] == 0x6c313072u) padDpuCount(padDpuPerf.fmt10);
            else if (fmt[l] == 0x52476841u) padDpuCount(padDpuPerf.fmtFp16);
            if (tr && (tr[l] == uint8_t(pad_dpu::Transfer::Pq) || tr[l] == uint8_t(pad_dpu::Transfer::Hlg)))
                padDpuCount(padDpuPerf.fmtHdr);
        }
    }
    if (reuse) {
        uint32_t mask = 0u;
        for (unsigned k = 0; k < route.count; ++k) {
            const auto &it = route.items[k];
            const unsigned p = pad_dpu::rm::ssppBase(it.pipe);
            const bool vig = pad_dpu::rm::isVig(it.pipe);
            const unsigned l = it.layer;
            if (it.rect == 1u) {
                padWrite(p + 0x18u, addr[l]);
            } else if (video[l].enabled()) {
                padWrite(p + 0x14u, addr[l] + video[l].yBase);
                padWrite(p + 0x18u, addr[l] + video[l].uvBase);
            } else if (ubwc[l].active) {
                padWrite(p + 0x14u, addr[l] + ubwc[l].pixelOffset);
                padWrite(p + 0x1cu, addr[l]);
                padClearPipeErrors(p, vig, vig ? it.pipe : (it.pipe - 4u));
                if (vig && padGeomScaled(geom[l])) padDpuCount(padDpuPerf.scaledUbwc);
            } else {
                padWrite(p + 0x14u, addr[l]);
            }
            mask |= pad_dpu::rm::ctlFlushBit(it.pipe);
        }
        if (padApplyBorderAndDim(bg, padDimArgb, false)) mask |= 0x3c0u;
        if (padVigWasUbwc || padDmaWasUbwc)
            __atomic_fetch_add(&opd2404_dpu_ubwc_flips, 1u, __ATOMIC_RELAXED);
        if (two) __atomic_fetch_add(&opd2404_dpu_detach_stats[33], 1u, __ATOMIC_RELAXED);
        else if (!simpleFull) __atomic_fetch_add(&opd2404_dpu_detach_stats[2], 1u, __ATOMIC_RELAXED);
        padLastFlushMask = mask;
        __asm__ volatile("dsb sy" ::: "memory");
        padWrite(0x16018, mask);
        __asm__ volatile("dsb sy" ::: "memory");
        return;
    }
    if (simpleFull && !padCustomMode) {
        const PadUbwcScanInfo &u = ubwc[0];
        const uint32_t f0 = fmt ? fmt[0] : 0u;
        const uint8_t t0 = tr ? tr[0] : 0u;
        for (unsigned i = 0; i < 4; ++i) {
            const unsigned p = padPipe(i);
            padProgramPipeSurface(p, true, i, addr[0], stride[0], bgraPat, u,
                                  padVigWasUbwc || padVigWasExtFmt, false, f0, t0);
        }
        uint32_t fMask = padPipeMask;
        if (padApplyBorderAndDim(bg, padDimArgb, false)) fMask |= 0x3c0u;
        padVigWasUbwc = u.active;
        padVigWasExtFmt = (f0 == 0x6c313072u || f0 == 0x52476841u || t0 != 0u);
        padUsedPipeMask = 0xfu;
        padUsedMrMask = 0u;
        padCurPlan = route;
        if (u.active) __atomic_fetch_add(&opd2404_dpu_ubwc_flips, 1u, __ATOMIC_RELAXED);
        padLastFlushMask = fMask | padShadowFlushMask;
        __asm__ volatile("dsb sy" ::: "memory");
        padWrite(0x16018, fMask);
        __asm__ volatile("dsb sy" ::: "memory");
        return;
    }
    if (!padDmaInited) padInitDmaPipes();
    if (route.usesDma45 && !padDma45Inited) padInitDma45();
    (void)padApplyBorderAndDim(bg, padDimArgb, false);
    const bool dpActive = opd2404_dpu_rm_dp_active();
    uint32_t fetchActive = 0u;
    uint32_t flushMask = (1u << 17) | 0x3c0u;
    for (unsigned pi = 0; pi < pad_dpu::rm::kNumPipes; ++pi) {
        if ((padUsedMrMask & (1u << pi)) && !(route.mrPipeMask & (1u << pi)) && (pi < 8u || !dpActive)) {
            padWrite(pad_dpu::rm::ssppBase(pi) + 0x170u, 0u);
            flushMask |= pad_dpu::rm::ctlFlushBit(pi);
        }
    }
    bool vigUbwc = false, dmaUbwc = false, vigTop = false;
    uint32_t ext[4][5]{};
    for (unsigned m = 0; m < 4u; ++m) ext[m][0] = (1u << 24);
    for (unsigned k = 0; k < route.count; ++k) {
        const auto &it = route.items[k];
        if (it.rect != 0u || !pad_dpu::rm::isVig(it.pipe)) continue;
        const unsigned i = it.pipe;
        const unsigned vigLayer = it.layer;
        const auto &v = video[vigLayer];
        const bool yuv = v.enabled();
        vigUbwc |= ubwc[vigLayer].active;
        vigTop |= it.stage >= 6u;
        if (!yuv && (padCscMask & (1u << i))) {
            padWrite(padPipe(i)+0x1a00, 0);
            padCscMask &= ~(1u<<i);
        }
        const PadScanGeom &g = geom[vigLayer];
        const bool scaled = padGeomScaled(g) || yuv;
        if (scaled && ubwc[vigLayer].active) padDpuCount(padDpuPerf.scaledUbwc);
        const uint32_t stepX = scaled ? static_cast<uint32_t>((uint64_t(g.sw) << 21) / g.dw) : (1u << 21);
        const uint32_t stepY = scaled ? static_cast<uint32_t>((uint64_t(g.sh) << 21) / g.dh) : (1u << 21);
        // Stock SM8650 libqseed3.so (QSEED3_V1_9_LITE, hw ver 0x3003) + msm_drm sde_hw_setup_scaler3:
        //   - cal_init_phase_core: pixel-center aligned start phase + 1/128 (0x4000) rounding bias
        //   - left_tap = 5, top_tap = 1, base_preload_h = 12, base_preload_v = 4
        //   - SW_PIX_EXT overfetch (left_ftch/right_ftch) supplies real neighbor pixels across
        //     interior VIG slice boundaries (x=750, 1500, 2250); repeats are zero because QSEED4
        //     handles edge repeat internally via preload_x = left_ftch - left_ext + 12 and
        //     preload_y = top_ftch - top_ext + 4, with QSEED3_SRC_SIZE = REQ_PIXELS.
        const int64_t gInitX = scaled ? (((int64_t(stepX) - (1LL << 21)) >> 1) + 0x4000LL) : 0LL;
        const int64_t gInitY = scaled ? (((int64_t(stepY) - (1LL << 21)) >> 1) + 0x4000LL) : 0LL;
        const auto qseedLeftExt = [](int64_t initPhase, int32_t tap) -> int32_t {
            const int64_t clean = initPhase & ~0x7fffLL;
            const int64_t need = clean - (int64_t(tap) << 21);
            if (need < 0) return static_cast<int32_t>((-need + 0x1fffffLL) >> 21);
            return -static_cast<int32_t>(need >> 21);
        };
        const auto qseedRightExt = [](int64_t initPhase, uint32_t outLen, uint32_t step, uint32_t srcLen, int32_t tap) -> int32_t {
            const int64_t endDiff = initPhase + int64_t(outLen - 1u) * int64_t(step) - (int64_t(srcLen - 1u) << 21);
            const int64_t clean = (endDiff & ~0x7fffLL) + (int64_t(tap) << 21) + ((endDiff & 0x1f8000LL) == 0 ? (1LL << 21) : 0LL);
            if (clean > 0) return static_cast<int32_t>((clean + 0x1fffffLL) >> 21);
            return -static_cast<int32_t>((-clean) >> 21);
        };
        {
            const unsigned p = padPipe(i);
            const unsigned q = p + 0xa00;
            const uint32_t ox0 = it.ox0, ox1 = it.ox1;
            const uint8_t fl = flip ? (flip[vigLayer] & 3u) : 0u;
            flushMask |= pad_dpu::rm::ctlFlushBit(it.pipe);
            fetchActive |= pad_dpu::rm::fetchActiveBit(it.pipe);
            const uint32_t outX = ox0 - padPairX0(it.slice), outY = g.dy, outW = ox1 - ox0, outH = g.dh;
            uint32_t srcX = 0, srcY = g.sy, srcW = 0, srcH = g.sh;
            uint32_t initX = 0, initY = 0;
            uint32_t peLr = 0, peTb = 0, reqW = 0, reqH = g.sh;
            uint32_t preloadX = 4u, preloadY = 2u;
            uint32_t uvPhaseX=0, uvPhaseY=0, uvPe=0, uvSize=0, uvLoadX=0, uvLoadY=0;
            if (!scaled) {
                srcX = (fl & 1u) ? (g.sx + g.sw - (ox1 - g.dx)) : (g.sx + (ox0 - g.dx));
                srcW = outW;
                reqW = srcW;
            } else {
                const int64_t p0 = gInitX + int64_t(ox0 - g.dx) * int64_t(stepX);
                int64_t relX0s = p0 >> 21;
                if (relX0s < 0) relX0s = 0;
                if (relX0s >= int64_t(g.sw)) relX0s = int64_t(g.sw) - 1;
                if (yuv) relX0s &= ~1LL;
                const uint32_t relX0 = static_cast<uint32_t>(relX0s);
                const int64_t pEnd = gInitX + int64_t(ox1 - 1u - g.dx) * int64_t(stepX);
                int64_t relX1s = (pEnd >> 21) + 1;
                if (relX1s <= relX0s) relX1s = relX0s + 1;
                if (yuv) relX1s = (relX1s + 1) & ~1LL;
                if (relX1s > int64_t(g.sw)) relX1s = int64_t(g.sw);
                const uint32_t relX1 = static_cast<uint32_t>(relX1s);
                srcX = g.sx + relX0;
                srcW = relX1 - relX0;

                const int64_t pipeInitX = p0 - (int64_t(relX0) << 21);
                initX = static_cast<uint32_t>(pipeInitX & 0x1fffffLL);
                initY = static_cast<uint32_t>(gInitY & 0x1fffffLL);

                const int32_t leftExt = qseedLeftExt(pipeInitX, 5);
                const int32_t rightExt = qseedRightExt(pipeInitX, outW, stepX, srcW, 5);
                const int32_t availLeft = static_cast<int32_t>(relX0);
                const int32_t availRight = static_cast<int32_t>(g.sw - relX1);
                int32_t leftFtch = (leftExt > 0) ? (leftExt < availLeft ? leftExt : availLeft) : leftExt;
                int32_t rightFtch = (rightExt > 0) ? (rightExt < availRight ? rightExt : availRight) : rightExt;
                if (leftFtch < -int32_t(srcW - 1u)) leftFtch = -int32_t(srcW - 1u);
                if (rightFtch < -int32_t(srcW - 1u)) rightFtch = -int32_t(srcW - 1u);
                if (int32_t(srcW) + leftFtch + rightFtch < 1) { leftFtch = 0; rightFtch = 0; }
                reqW = static_cast<uint32_t>(int32_t(srcW) + leftFtch + rightFtch);
                // SSPP_SW_PIX_EXT_C*_LR (sde_hw_sspp_setup_pe_config / dpu_hw_sspp_v13):
                //   [31:24]=right_ftch, [23:16]=right_rpt(0), [15:8]=left_ftch, [7:0]=left_rpt(0)
                peLr = ((static_cast<uint32_t>(rightFtch) & 0xffu) << 24) |
                       ((static_cast<uint32_t>(leftFtch) & 0xffu) << 8);

                const int32_t topExt = qseedLeftExt(gInitY, 1);
                peTb = 0u;
                reqH = srcH;

                int32_t plX = leftFtch - leftExt + 12;
                int32_t plY = -topExt + 4;
                if (plX < 1) plX = 1;
                if (plX > 127) plX = 127;
                if (plY < 1) plY = 1;
                if (plY > 127) plY = 127;
                preloadX = static_cast<uint32_t>(plX);
                preloadY = static_cast<uint32_t>(plY);
                if (yuv) {
                    // Calculate CbCr taps in the subsampled coordinate
                    // system before masking the signed phase. Halving
                    // the encoded luma phase loses one bit at seams.
                    const int64_t x = (pipeInitX >> 1) - (1LL<<19);
                    const int64_t y = (gInitY >> 1) - (1LL<<19);
                    uvPhaseX = uint32_t(x) & 0x1fffffu;
                    uvPhaseY = uint32_t(y) & 0x1fffffu;
                    const int32_t le = qseedLeftExt(x, 5);
                    const int32_t re = qseedRightExt(x, outW, stepX/2, srcW/2, 5);
                    const int32_t left = le < 0 ? 0 : le < availLeft/2 ? le : availLeft/2;
                    const int32_t right = re < 0 ? 0 : re < availRight/2 ? re : availRight/2;
                    uvPe = (uint32_t(left)<<8) | (uint32_t(right)<<24);
                    uvSize = ((srcH/2)<<16) | (srcW/2 + left + right);
                    uvLoadX = uint32_t(12 + left - le);
                    uvLoadY = uint32_t(4 - qseedLeftExt(y, 1));
                }
            }
            const uint32_t srcSize = (srcH << 16) | srcW;
            const uint32_t reqSize = (reqH << 16) | reqW;
            padWrite(p + 0x00, srcSize);
            padWrite(p + 0x08, (srcY << 16) | srcX);
            padWrite(p + 0x0c, (outH << 16) | outW);
            padWrite(p + 0x10, (outY << 16) | outX);
            // SM8650 (DPU 10.0) requires MDSS_MDP_OP_PE_OVERRIDE (BIT 31) and explicit
            // SW_PIX_EXT programming on every active pipe (both unscaled and scaled).
            if (yuv) {
                padProgramVideo(i, addr[vigLayer], v);
                if (fl) padWrite(p + 0x38u, padRead(p + 0x38u) | ((fl & 1u) ? (1u << 13) : 0u) | ((fl & 2u) ? (1u << 14) : 0u));
                padCscMask |= 1u << i;
                if (v.transfer != 0u) padPipeCpMask |= (1u << i);
                else padPipeCpMask &= ~(1u << i);
            } else {
                const uint32_t flFmt = fmt ? fmt[vigLayer] : 0u;
                const uint8_t tl = tr ? tr[vigLayer] : 0u;
                padProgramPipeSurface(p, true, i, addr[vigLayer], stride[vigLayer], bgraPat,
                                      ubwc[vigLayer], true, scaled, flFmt, tl, fl);
            }
            if (!(route.mrPipeMask & (1u << it.pipe))) padWrite(p + 0x170u, 0u);
            padWrite(p + 0x100, peLr);
            padWrite(p + 0x104, peTb);
            padWrite(p + 0x108, reqSize);
            padWrite(p + 0x110, yuv ? uvPe : peLr);
            padWrite(p + 0x114, peTb);
            padWrite(p + 0x118, yuv ? uvSize : reqSize);
            padWrite(p + 0x120, peLr);
            padWrite(p + 0x124, peTb);
            padWrite(p + 0x128, reqSize);
            if (scaled) {
                const uint32_t preloadReg = ((yuv ? uvLoadY : preloadY) << 24) |
                                            ((yuv ? uvLoadX : preloadX) << 16) | (preloadY << 8) | preloadX;
                padWrite(q + 0x90, initX & 0x1fffffu);
                padWrite(q + 0x94, initY & 0x1fffffu);
                padWrite(q + 0x98, yuv ? uvPhaseX : initX);
                padWrite(q + 0x9c, yuv ? uvPhaseY : initY);
                padWrite(q + 0x10, stepX & 0xffffffu);
                padWrite(q + 0x14, stepY & 0xffffffu);
                padWrite(q + 0x18, yuv ? (stepX/2u) : stepX);
                padWrite(q + 0x1c, yuv ? (stepY/2u) : stepY);
                padWrite(q + 0x20, preloadReg);
                padWrite(q + 0x40, reqSize);
                padWrite(q + 0x44, yuv ? uvSize : reqSize);
                padWrite(q + 0x48, (outH << 16) | outW);
                // EN | BIL(3)<<16 | NON_DX(BIT14) | ALPHA_EN(BIT10) | ALPHA_BIL(1)<<29
                const uint32_t vFmt = fmt ? fmt[vigLayer] : 0u;
                const bool isDx = v.ten || vFmt == 0x6c313072u || vFmt == 0x52476841u;
                padWrite(q + 0x04, 1u | (3u<<16) | (isDx ? 0u : 1u<<14) |
                         (yuv ? (1u<<12) | (3u<<24) : (1u<<10) | (1u<<29)));
            } else {
                padWrite(q + 0x04, padQseedOpSaved[i]);
            }
        }
    }
    // Program DMA0..5 REC0 items, then SmartDMA v2.5 REC1 items (after REC0 sets YSTRIDE0[15:0]).
    for (unsigned k = 0; k < route.count; ++k) {
        const auto &it = route.items[k];
        if (it.rect != 0u || pad_dpu::rm::isVig(it.pipe)) continue;
        const unsigned dIdx = it.pipe - 4u;
        const unsigned dmaLayer = it.layer;
        dmaUbwc |= ubwc[dmaLayer].active;
        const PadScanGeom &g = geom[dmaLayer];
        const uint8_t fl = flip ? (flip[dmaLayer] & 3u) : 0u;
        fetchActive |= pad_dpu::rm::fetchActiveBit(it.pipe);
        flushMask |= pad_dpu::rm::ctlFlushBit(it.pipe);
        const unsigned d = padDma(dIdx);
        const uint32_t outX = it.ox0 - padPairX0(it.slice), outY = g.dy;
        const uint32_t outW = it.ox1 - it.ox0, outH = g.dh;
        const uint32_t srcX = (fl & 1u) ? (g.sx + g.sw - (it.ox1 - g.dx)) : (g.sx + (it.ox0 - g.dx));
        const uint32_t srcSize = (outH << 16) | outW;
        padWrite(d + 0x00, srcSize);
        padWrite(d + 0x08, (g.sy << 16) | srcX);
        padWrite(d + 0x0c, srcSize);
        padWrite(d + 0x10, (outY << 16) | outX);
        padProgramPipeSurface(d, false, dIdx, addr[dmaLayer], stride[dmaLayer], bgraPat,
                              ubwc[dmaLayer], true, false,
                              fmt ? fmt[dmaLayer] : 0u, tr ? tr[dmaLayer] : 0u, fl);
        padWrite(d + 0x100, 0u); padWrite(d + 0x104, 0u); padWrite(d + 0x108, srcSize);
        padWrite(d + 0x110, 0u); padWrite(d + 0x114, 0u); padWrite(d + 0x118, srcSize);
        padWrite(d + 0x120, 0u); padWrite(d + 0x124, 0u); padWrite(d + 0x128, srcSize);
        if (!(route.mrPipeMask & (1u << it.pipe))) padWrite(d + 0x170u, 0u);
    }
    for (unsigned k = 0; k < route.count; ++k) {
        const auto &it = route.items[k];
        if (it.rect != 1u) continue;
        const unsigned l = it.layer;
        const unsigned p = pad_dpu::rm::ssppBase(it.pipe);
        const PadScanGeom &g = geom[l];
        const uint32_t outX = it.ox0 - padPairX0(it.slice), outW = it.ox1 - it.ox0, outH = it.oy1 - it.oy0;
        const uint32_t srcX = g.sx + (it.ox0 - g.dx);
        const uint32_t sz = (outH << 16) | outW;
        pad_dpu::PixelFormat pf{padFormat, bgraPat, 4u, false, false, false};
        const uint32_t f = fmt ? fmt[l] : 0u;
        if (f && f != 0x42475241u && f != 0x26424741u)
            (void)pad_dpu::decodePixelFormat(f, 0u, padFormat, padPattern, pf);
        padWrite(p + 0x160u, sz);
        padWrite(p + 0x164u, (it.oy0 << 16) | outX);
        padWrite(p + 0x16cu, sz);
        padWrite(p + 0x168u, (g.sy << 16) | srcX);
        padWrite(p + 0x174u, pf.srcFormat);
        padWrite(p + 0x178u, pf.unpackPattern);
        padWrite(p + 0x17cu, 1u << 31);
        padWrite(p + 0x18u, addr[l]);
        padWrite(p + 0x24u, (padRead(p + 0x24u) & 0xffffu) | ((stride[l] & 0xffffu) << 16));
        padWrite(p + 0x170u, (it.mrMode == pad_dpu::rm::kTimeMx) ? 7u : 3u);
        flushMask |= pad_dpu::rm::ctlFlushBit(it.pipe);
    }
    for (unsigned i = 0; i < 4u; ++i) {
        if (!(route.pipeMask & (1u << i))) {
            padWrite(padPipe(i) + 0xa04u, padQseedOpSaved[i]);
            if (padCscMask & (1u << i)) { padWrite(padPipe(i) + 0x1a00u, 0u); padCscMask &= ~(1u << i); }
        }
    }
    for (unsigned k = 0; k < route.count; ++k) {
        const auto &it = route.items[k];
        if (padVig1OutXy == 750u) {
            const unsigned baseLm = (it.slice / 2u) * 2u;
            pad_dpu::rm::encodeStage(it.pipe, it.rect, it.stage, ext[baseLm]);
            pad_dpu::rm::encodeStage(it.pipe, it.rect, it.stage, ext[baseLm + 1u]);
        } else {
            pad_dpu::rm::encodeStage(it.pipe, it.rect, it.stage, ext[it.slice]);
        }
    }
    for (unsigned m = 0; m < 4u; ++m) {
        padWrite(0x16000u + m * 4u, ext[m][0]);
        padWrite(0x16040u + m * 4u, ext[m][1]);
        padWrite(0x16070u + m * 4u, ext[m][2]);
        padWrite(0x160a0u + m * 4u, ext[m][3]);
        padWrite(0x160b8u + m * 4u, ext[m][4]);
    }
    for (unsigned pi = 0; pi < pad_dpu::rm::kNumPipes; ++pi) {
        if ((padUsedPipeMask & (1u << pi)) && !(route.pipeMask & (1u << pi)) && (pi < 8u || !dpActive))
            flushMask |= pad_dpu::rm::ctlFlushBit(pi);
    }
    padWrite(0x160fc, fetchActive);
    padCustomMode = !simpleFull;
    padDmaWasActive = (route.pipeMask & 0x3f0u) != 0u;
    padUsedPipeMask = route.pipeMask;
    padUsedMrMask = route.mrPipeMask;
    padCurPlan = route;
    padVigWasOnTop = vigTop;
    padVigWasUbwc = vigUbwc;
    padDmaWasUbwc = dmaUbwc;
    if (route.borrowed) padDpuCount(padDpuPerf.rmBorrows);
    if (route.usesDma45) padDpuCount(padDpuPerf.rmDma45);
    if (route.usesMr) padDpuCount(padDpuPerf.rmMultiRect);
    if (anyFlip) padDpuCount(padDpuPerf.flipFlips);
    if (padVigWasUbwc || padDmaWasUbwc) __atomic_fetch_add(&opd2404_dpu_ubwc_flips, 1u, __ATOMIC_RELAXED);
    if (two) __atomic_fetch_add(&opd2404_dpu_detach_stats[33], 1u, __ATOMIC_RELAXED);
    else if (!simpleFull) __atomic_fetch_add(&opd2404_dpu_detach_stats[2], 1u, __ATOMIC_RELAXED);
    padLastFlushMask = flushMask | padShadowFlushMask;
    __asm__ volatile("dsb sy" ::: "memory");
    padWrite(0x16018, flushMask);
    __asm__ volatile("dsb sy" ::: "memory");
}
void padProgramLayers(const bool *active, const uint32_t *addr, const unsigned *stride,
                      const PadScanGeom *geom, const PadUbwcScanInfo *ubwc,
                      const pad_dpu::Video *video, const pad_dpu::rm::Plan &route,
                      const uint32_t *fmt = nullptr, const uint8_t *tr = nullptr,
                      const uint8_t *flip = nullptr, uint32_t bg = 0u) {
    const auto began=mach_absolute_time();
    const auto writes=padRegWrites;
    const pad_dpu::FetchLayout previous{padCurActive,padCurStride,padCurGeom,padCurUbwcInfo,padCurVideo,padCurFormat,padCurTransfer};
    const pad_dpu::FetchLayout requested{active,stride,geom,ubwc,video,fmt,tr};
    bool flipSame = true;
    for (unsigned l = 0; l < kPadLayers; ++l)
        if (active[l] && (flip ? flip[l] : 0u) != padCurFlip[l]) { flipSame = false; break; }
    // Only the two-interface latch publishes a reusable register image.
    // Cursor-only updates, cancellation and timing changes invalidate it.
    padLayoutQueued=padPending && !padCanceled && !padChangingMode && !padBlanked && route.activeMask;
    const bool reuse=padLayoutQueued && padLayoutLatched && !padShadowFlushMask &&
        padCurPlan.count > 0 && !(padCurPlan.usesDma45 && opd2404_dpu_rm_dp_active()) &&
        caiNextBoot==caiShownBoot && caiNextTurn==caiShownTurn && caiNextMounted==caiShownMounted && flipSame && bg == padCurBg &&
        &opd2404_dpu_reuse_layout && __atomic_load_n(&opd2404_dpu_reuse_layout,__ATOMIC_RELAXED) &&
        requested.matches(previous);
    padLayoutLatched=false;
    padProgramLayerState(active,addr,stride,geom,ubwc,video,reuse ? padCurPlan : route,reuse,fmt,tr,flip,bg);
    const auto elapsed=mach_absolute_time()-began;
    unsigned kind=0;
    for (unsigned i=0;i<kPadLayers;++i) if (active[i]) {
        if (video[i].enabled()) { kind=2; break; }
        if (geom[i].scaled()) kind=1;
    }
    auto &p=padPrograms[kind][reuse ? 1 : 0];
    __atomic_fetch_add(&p.writes,uint32_t(padRegWrites-writes),__ATOMIC_RELAXED);
    __atomic_fetch_add(&p.ticks,elapsed,__ATOMIC_RELAXED);
    __atomic_fetch_add(&p.calls,1ull,__ATOMIC_RELAXED);
}
void padProgram(bool tail, uint32_t directAddress = 0, unsigned directStride = 0,
                PadUbwcScanInfo directUbwc = {}, uint32_t directFormat = 0u, uint8_t directTransfer = 0u) {
    if (directAddress) {
        const bool active[kPadLayers] = {true, false};
        const uint32_t addr[kPadLayers] = {directAddress, 0u};
        const unsigned stride[kPadLayers] = {directStride, 0u};
        const PadScanGeom geom[kPadLayers] = {padFullGeom, padFullGeom};
        const PadUbwcScanInfo ubwc[kPadLayers] = {directUbwc, {}};
        const uint32_t fmts[kPadLayers] = {directFormat, 0u};
        const uint8_t trs[kPadLayers] = {directTransfer, 0u};
        pad_dpu::Video video[kPadLayers]{};
        pad_dpu::rm::LayerCaps caps[kPadLayers]{};
        padBuildRmCaps(active, geom, video, ubwc, fmts, trs, nullptr, caps);
        pad_dpu::rm::Plan route{};
        if (pad_dpu::rm::allocate(active, geom, video, caps, !opd2404_dpu_rm_dp_active(),
                                  padVig1OutXy == 750u, route))
            padProgramLayers(active, addr, stride, geom, ubwc, video, route, fmts, trs, nullptr, 0u);
        return;
    }
    if (padPipeCpMask) {
        const bool dpActive = opd2404_dpu_rm_dp_active();
        for (unsigned i = 0; i < 6u; ++i) {
            if (i < 4u && (padPipeCpMask & (1u << i))) { padWrite(padPipe(i) + 0x200u, 0u); padWrite(padPipe(i) + 0x700u, 0u); }
            if ((i < 4u || !dpActive) && (padPipeCpMask & (1u << (4u + i)))) { padWrite(padDma(i) + 0x200u, 0u); padWrite(padDma(i) + 0x700u, 0u); }
        }
        padPipeCpMask = 0u;
    }
    padVigWasExtFmt = false;
    padLayoutQueued=padLayoutLatched=false;
    if (padCscMask) {
        for (unsigned i=0; i<4; ++i) if (padCscMask & (1u<<i)) padWrite(padPipe(i)+0x1a00, 0);
        padCscMask = 0;
    }
    const unsigned address = tail ? padTail : padBase;
    const unsigned stride = tail ? padPitch : 12000;
    const uint32_t fmt = tail ? 0x2243f : padFormat;
    const uint32_t pat = tail ? (padPattern & 0xffffff) : padPattern;
    uint32_t flushMask = padPipeMask;
    if (padCustomMode) {
        for (unsigned i = 0; i < 4; ++i) {
            const unsigned p = padPipe(i);
            const unsigned q = p + 0xa00;
            const uint32_t outX = i * 750u - padPairX0(i);
            const uint32_t bootSz = (padHeight << 16) | 750u;
            padWrite(p + 0x00, bootSz);
            padWrite(p + 0x08, i * 750u);
            padWrite(p + 0x0c, bootSz);
            padWrite(p + 0x10, outX);
            padWrite(p + 0x38, padOpModeSaved[i] | (1u << 31));
            padWrite(p + 0x100, 0u);
            padWrite(p + 0x104, 0u);
            padWrite(p + 0x108, bootSz);
            padWrite(p + 0x110, 0u);
            padWrite(p + 0x114, 0u);
            padWrite(p + 0x118, bootSz);
            padWrite(p + 0x120, 0u);
            padWrite(p + 0x124, 0u);
            padWrite(p + 0x128, bootSz);
            padWrite(q + 0x04, padQseedOpSaved[i]);
            padWrite(0x16000 + i * 4, padCtlLayerSaved[i]);
            padWrite(0x16040 + i * 4, 0u);
            padWrite(0x16070 + i * 4, 0u);
            padWrite(0x160a0 + i * 4, 0u);
            padWrite(0x160b8 + i * 4, 0u);
        }
        const bool dpActive = opd2404_dpu_rm_dp_active();
        for (unsigned pi = 0; pi < pad_dpu::rm::kNumPipes; ++pi) {
            if ((padUsedMrMask & (1u << pi)) && (pi < 8u || !dpActive))
                padWrite(pad_dpu::rm::ssppBase(pi) + 0x170u, 0u);
            if ((padUsedPipeMask & (1u << pi)) && pi >= 4u && (pi < 8u || !dpActive))
                flushMask |= pad_dpu::rm::ctlFlushBit(pi);
        }
        padWrite(0x160fc, 0xf0000u);
        flushMask |= (padDmaWasActive ? padDmaPipeMask : 0u) | (1u << 17) | 0x3c0u;
        padCustomMode = false;
        padDmaWasActive = false;
        padVigWasOnTop = false;
        padUsedPipeMask = 0xfu;
        padUsedMrMask = 0u;
        padCurPlan = {};
    }
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned p = padPipe(i);
        padWrite(p + 0x14, address);
        padWrite(p + 0x24, stride);
        // sde_hw_sspp_setup_format, interleaved RGB888: tight, three 8-bit components.
        padWrite(p + 0x30, fmt);
        padWrite(p + 0x34, pat);
        if (padVigWasUbwc) {
            padWrite(p + 0x18, 0u);
            padWrite(p + 0x1c, 0u);
            padWrite(p + 0x20, 0u);
            padWrite(p + 0x28, 0u);
            padWrite(p + 0x38, padOpModeSaved[i] | (1u << 31));
            padWrite(p + 0x44, 0u);
            padWrite(p + 0x48, padFetchCfgSaved[i] ? padFetchCfgSaved[i] : 0x000c0087u);
            padClearPipeErrors(p,true,i);
        }
    }
    padVigWasUbwc = false;
    padDmaWasUbwc = false;
    padLastFlushMask = flushMask | padShadowFlushMask;
    __asm__ volatile("dsb sy" ::: "memory");
    padWrite(0x16018, flushMask);
    __asm__ volatile("dsb sy" ::: "memory");
}
bool padWaitBootLatch() {
    uint32_t frame[2] = {padRead(0x360ac), padRead(0x370ac)};
    for (unsigned i = 0; i < 60; ++i) {
        if (!(padRead(0x16018) & padLastFlushMask) && padRead(0x360ac) != frame[0] &&
            padRead(0x370ac) != frame[1]) return true;
        IOSleep(1);
    }
    return false;
}
const OriginalLegacySwapRequest *padFamilyCurrent() const {
    const OriginalLegacySwapRequest *current = nullptr;
    memcpy(&current, reinterpret_cast<const uint8_t *>(this) + kLegacyCurrentSwap, sizeof(current));
    return current;
}
void padRecordQueueStats(const OriginalLegacySwapRequest *request) {
    if (!padLastLatchUs) return;
    unsigned depth=0;
    const uint64_t accepted=padValidatedTime(request,&depth);
    if (!accepted) return;
    ++opd2404_swap_queue[0];
    if (accepted <= padLastLatchUs) ++opd2404_swap_queue[1];
    else opd2404_swap_queue[2] += accepted - padLastLatchUs;
    opd2404_swap_queue[3] += nowUs() - accepted;
    if (depth > opd2404_swap_queue[4]) opd2404_swap_queue[4] = depth;
}
void padFinishSubmitCommon(const OriginalLegacySwapRequest *request, bool isDirect) {
    padReleaseReservations();
    padRecoveryStage = 0;
    
    const bool allowOverlap=padOverlapEnabled() && caiCadence.get(CaiCadence::Visible)>=2u &&
        !__atomic_load_n(&opd2404_committed_swaps[2],__ATOMIC_RELAXED) &&
        !__atomic_load_n(&opd2404_display_queue_events[1],__ATOMIC_RELAXED) &&
        !padDpuDiag.retireFailCount;
    if (isDirect && padCommitDirect && allowOverlap && activateOnlyPendingSwap(request)) {
        padActiveRequest = request;
        __atomic_fetch_add(&opd2404_committed_swaps[0], 1, __ATOMIC_RELAXED);
    }
    ++opd2404_flip_stats[1];
    const bool irqTiming = padVblankSource && padVblankMisses < 2;
    caiPhase.first=false;
    caiPhase.pending=0;
    if (isDirect && padHaveDirectCounter && !padBlanked && !padChangingMode &&
        !padCanceled && caiUsePanelTiming()) {
        const uint64_t now=mach_absolute_time(), p=caiPanelPeriod();
        const uint64_t edge=caiPhase.predict(now,p,padFrame[0]-padLastCounter[0],
                                           padFrame[1]-padLastCounter[1]);
        if (edge) {
            uint64_t lead=0, fine=0;
            nanoseconds_to_absolutetime(750000,&lead);
            nanoseconds_to_absolutetime(150000,&fine);
            // Keep the interrupt as primary. A healthy IRQ cancels this
            // watchdog before it fires. Only polling mode wakes *before* edge.
            const bool coarse=!irqTiming && edge-now>lead+fine;
            const uint64_t deadline=irqTiming ? edge+fine : (coarse ? edge-lead : now+fine);
            if (padTimer->wakeAtTime(kIOTimeOptionsWithLeeway,deadline,0)==kIOReturnSuccess) {
                caiPhase.pending=edge;
                caiPhase.first=coarse || irqTiming;
                cai_timing::note(irqTiming ? cai_timing::PhaseIrq :
                                 (coarse ? cai_timing::PhaseArm : cai_timing::PhaseFine));
                return;
            }
        }
    }
    padTimer->setTimeoutUS(irqTiming ? (1200000u / padActivePanelHz) : 200u);
}
void padStartLatchWindow() {
    // Enabling INTF1 clears its old sticky status. Do this BEFORE sampling
    // the two counters and programming CTL_FLUSH, or an edge arriving during
    // programming may be cleared as stale. The interrupt only schedules work
    // on this same gated loop. padLatch still verifies both links and flush.
    padPendingIrqEdge = 0;
    padPendingIrqCont = 0;
    padArmVblank();
    for (unsigned i = 0; i < 2; ++i) padFrame[i] = padRead(0x360ac + i * 0x1000);
}
void padWatchScanout(unsigned i,int slot) {
    const bool watch=slot>=0 && !padNextVideo[i].enabled() &&
        (padNextGeom[i].scaled() || padSlotCompMem[slot]!=nullptr ||
         padNextFormat[i]==0x52476841u || padNextFormat[i]==0x42475241u);
    const uint64_t key=watch ? directSlots[slot].physical : 0;
    if (watch) {
        if(padNextFormat[i]==0x52476841u && padSwapProbesEnabled()) padDpuCount(caiFp16[1]);
        padArmedSlots|=1u<<slot;
        padDpuCount(padPlaneUse.armed);
        if (!padNextUbwcInfo[i].active) padDpuCount(padPlaneUse.linear);
        if (key==__atomic_load_n(padPlaneUse.shown+i,__ATOMIC_ACQUIRE)) padDpuCount(padPlaneUse.repeated);
    }
    __atomic_store_n(padPlaneUse.next+i,key,__ATOMIC_RELEASE);
    __atomic_store_n(padPlaneUse.anchors+i,watch && padSlotCompMem[slot] ? padSlotIosPa0[slot] : 0,__ATOMIC_RELEASE);
}
void padWatchLatch(bool clear) {
    padLayoutLatched=padLayoutQueued && !clear && !padCanceled && !padLate &&
                     !padRecoveryStage && !padBlanked && !padChangingMode;
    padLayoutQueued=false;
    if (clear) padReleaseReservations();
    bool released=false;
    for (unsigned i=0; i<kPadLayers; ++i) {
        const auto pending=__atomic_load_n(padPlaneUse.next+i,__ATOMIC_ACQUIRE);
        const auto shown=__atomic_load_n(padPlaneUse.shown+i,__ATOMIC_ACQUIRE);
        released |= clear ? (shown || pending) : (shown && shown!=pending);
        __atomic_store_n(padPlaneUse.shown+i,clear ? 0 : pending,__ATOMIC_RELEASE);
        __atomic_store_n(padPlaneUse.next+i,0,__ATOMIC_RELEASE);
        if (clear) __atomic_store_n(padPlaneUse.anchors+i,0,__ATOMIC_RELEASE);
    }
    uint32_t retiredSlots=padScanningSlots & ~padArmedSlots;
    padScanningSlots=clear ? 0 : padArmedSlots;
    padArmedSlots=0;
    padPublishScanoutKeys();
    // A plane move may leave the same physical buffer on another layer.
    // Count once before waking producers. The waiter count is global and
    // cannot identify which buffer any particular producer is waiting for.
    if (!clear && released && retiredSlots && cai_timing::observing(padStart) &&
        &opd2404_scanout_waits &&
        __atomic_load_n(opd2404_scanout_waits+4,__ATOMIC_RELAXED) &&
        cai_timing::observing(mach_absolute_time())) {
        while (retiredSlots) {
            const auto key=directSlots[__builtin_ctz(retiredSlots)].physical;
            if (key && !opd2404_scanout_busy(key)) {
                __atomic_fetch_add(&cai_timing::scanoutReleaseWithWaiters,1ull,__ATOMIC_RELAXED);
                break;
            }
            retiredSlots&=retiredSlots-1;
        }
    }
    if (released && opd2404_scanout_released) opd2404_scanout_released();
}
void padSubmit(const OriginalLegacySwapRequest *request, int slot = -1, unsigned stride = 0,
               uint32_t fourcc = 0u, uint8_t transfer = 0u) {
    if (slot >= 0) padRecordQueueStats(request);
    __asm__ volatile("dsb sy" ::: "memory");
    padStart = mach_absolute_time();
    padPending = request;
    padCanceled = false;
    transferred = true;
    shadowValid = false;
    padLate = false;
    pendingSlot = slot;
    padPendingSlot1 = -1;
    padNextTail = slot < 0 && !padTailShown;
    padNextStride = stride;
    padNextStride1 = 0;
    padNextActive[0] = (slot >= 0);
    padNextActive[1] = false;
    padNextGeom[0] = padFullGeom;
    padNextGeom[1] = padFullGeom;
    OSSafeReleaseNULL(padNextView1);
    const PadUbwcScanInfo u = (slot >= 0) ? padQuerySlotUbwc(slot, stride, padFullGeom) : PadUbwcScanInfo{};
    padNextUbwcInfo[0] = u;
    padNextUbwcInfo[1] = {};
    padNextUbwc = u.active;
    for (unsigned l=0; l<kPadLayers; ++l) {
        padNextVideo[l] = {};
        padNextFormat[l] = (l == 0 && slot >= 0) ? fourcc : 0u;
        padNextTransfer[l] = (l == 0 && slot >= 0) ? transfer : 0u;
        padNextFlip[l] = 0u;
        if (l < 2) continue;
        padExtraPending[l-2] = -1;
        padExtraStride[l-2] = 0;
        OSSafeReleaseNULL(padExtraNext[l-2]);
        padNextUbwcInfo[l] = {};
        padNextActive[l] = false;
    }
    padStartLatchWindow();
    for (unsigned i=0;i<kPadLayers;++i) padWatchScanout(i,i==0 ? slot : -1);
    caiArmPanel(slot>=0 && !u.active,fourcc,stride);
    padNextBg = 0u;
    padProgram(padNextTail, slot >= 0 ? directSlots[slot].iova : 0, stride, u, fourcc, transfer);
    padFinishSubmitCommon(request, slot >= 0);
}
void padSubmitLayers(const OriginalLegacySwapRequest *request, const bool *active,
                     const int *slots, const unsigned *strides, const PadScanGeom *geoms,
                     const pad_dpu::Video *video, const PadSwapPlan &plan, const pad_dpu::rm::Plan &route,
                     const uint32_t *fmts = nullptr, const uint8_t *trs = nullptr,
                     const uint8_t *flips = nullptr) {
    padRecordQueueStats(request);
    __asm__ volatile("dsb sy" ::: "memory");
    padStart = mach_absolute_time();
    padPending = request;
    padCanceled = false;
    transferred = true;
    shadowValid = false;
    padLate = false;
    pendingSlot = active[0] ? slots[0] : -1;
    padPendingSlot1 = active[1] ? slots[1] : -1;
    padNextTail = false;
    padNextStride = active[0] ? strides[0] : 0u;
    padNextStride1 = active[1] ? strides[1] : 0u;
    padNextUbwc = false;
    uint32_t addrs[kPadLayers]{};
    for (unsigned l=0; l<kPadLayers; ++l) {
        padNextActive[l] = active[l];
        padNextGeom[l] = geoms[l];
        padNextVideo[l] = video[l];
        padNextFormat[l] = (active[l] && fmts) ? fmts[l] : 0u;
        padNextTransfer[l] = (active[l] && trs) ? trs[l] : 0u;
        padNextFlip[l] = (active[l] && flips) ? flips[l] : 0u;
        if (l >= 2) {
            padExtraPending[l-2] = active[l] ? slots[l] : -1;
            padExtraStride[l-2] = active[l] ? strides[l] : 0;
        }
        if (active[l]) {
            addrs[l] = directSlots[slots[l]].iova;
            padNextUbwcInfo[l] = plan.layers[l].updated ? padQuerySlotUbwc(slots[l], strides[l], geoms[l]) :
                                                         padCurUbwcInfo[l];
            padNextUbwc |= padNextUbwcInfo[l].active;
        } else padNextUbwcInfo[l] = {};
    }
    padStartLatchWindow();
    for (unsigned i=0;i<kPadLayers;++i) padWatchScanout(i,active[i]?slots[i]:-1);
    caiArmPanel((route.activeMask&1u) && geoms[0]==padFullGeom && !video[0].enabled() &&
                !padNextUbwcInfo[0].active,padNextFormat[0],padNextStride,route.activeMask!=1u);
    padNextBg = plan.background;
    padProgramLayers(active, addrs, strides, geoms, padNextUbwcInfo, video, route,
                     padNextFormat, padNextTransfer, padNextFlip, plan.background);
    padFinishSubmitCommon(request, true);
}
void padFillSwapDiag(uint32_t out[16], uint32_t exitCode, bool sampleHw) {
    const auto *pendReq = pendingSwapRequest();
    const auto *famCur = padFamilyCurrent();
    uint32_t fMs = 0;
    if (fenceSince) {
        uint64_t fNs = 0;
        absolutetime_to_nanoseconds(mach_absolute_time() - fenceSince, &fNs);
        fMs = static_cast<uint32_t>(fNs / 1000000ULL);
    }
    uint32_t fIssued = 0, fRet = 0;
    if (sampleHw) (void)opd2404_frame_fences(&fIssued, &fRet);
    out[0] = transferred ? 1u : 0u;
    out[1] = padPending ? 1u : 0u;
    out[2] = padActiveRequest ? 1u : 0u;
    out[3] = famCur ? ((famCur == padActiveRequest) ? 2u : 1u) : 0u;
    out[4] = pendReq ? ((pendReq == padPending) ? 2u : 1u) : 0u;
    out[5] = (pendReq && isValidated(pendReq)) ? 1u : 0u;
    out[6] = fenceFor ? ((fenceFor == pendReq) ? 2u : 1u) : 0u;
    out[7] = fMs;
    out[8] = padTimedRequest ? 1u : 0u;
    out[9] = (sampleHw && padDpu) ? padRead(0x16018) : 0u;
    out[10] = padLastFlushMask;
    out[11] = validatedCount();
    out[12] = exitCode;
    out[13] = (padValActive[0] ? 1u : 0u) | (padValActive[1] ? 2u : 0u) |
              (padCurActive[0] ? 4u : 0u) | (padCurActive[1] ? 8u : 0u) |
              (padBlanked ? 16u : 0u) | (padCustomMode ? 32u : 0u);
    out[14] = fenceTarget;
    out[15] = sampleHw ? fRet : fIssued;
}
void padUpdateLiveDiag(uint32_t exitCode) {
    // The timeout snapshot always captures fresh state plus the last exit code.
    if (!padSwapProbesEnabled()) {
        padDpuDiag.liveSnap[12] = exitCode;
        return;
    }
    padFillSwapDiag(padDpuDiag.liveSnap, exitCode, false);
}
void padRecordClearSnap() {
    ++padDpuDiag.clearCount;
    padFillSwapDiag(padDpuDiag.clearSnap, padDpuDiag.liveSnap[12], true);
}
void padRecordUnvalidatedHead(const OriginalLegacySwapRequest *request) {
    if (!request) return;
    ++padDpuDiag.unvalReqCount;
    const auto *bytes = reinterpret_cast<const unsigned char *>(request);
    memcpy(&padDpuDiag.unvalMeta[0], bytes + kRequestMasks, 4);
    memcpy(&padDpuDiag.unvalMeta[1], bytes + kRequestMasks + 4, 4);
    OSObject *surfaces[4] = {};
    memcpy(surfaces, bytes + kRequestSurfaces, sizeof(surfaces));
    padDpuDiag.unvalMeta[2] = (surfaces[0] ? 1u : 0u) | (surfaces[1] ? 2u : 0u) |
                              (surfaces[2] ? 4u : 0u) | (surfaces[3] ? 8u : 0u);
}
bool padAdoptUnvalidatedSwap(const OriginalLegacySwapRequest *request) {
    if (!request) return false;
    padRecordUnvalidatedHead(request);
    uint32_t width = 0, height = 0;
    getDisplayDimensions(&width, &height);
    bool curScaled[kPadLayers]{};
    for (unsigned l=0; l<kPadLayers; ++l)
        curScaled[l] = padCurActive[l] && padGeomScaled(padCurGeom[l]);
    PadSwapPlan plan{};
    unsigned reason = 0;
    if (!padExtractSwap(request, width, height, padCurActive, curScaled, &plan, &reason)) {
        const auto *bytes = reinterpret_cast<const unsigned char *>(request);
        uint32_t upd = 0;
        memcpy(&upd, bytes + kRequestMasks, 4);
        OSObject *surfaces[4] = {};
        memcpy(surfaces, bytes + kRequestSurfaces, sizeof(surfaces));
        if (surfaces[0] || surfaces[1] || surfaces[2] || surfaces[3]) return false;
        plan = {};
        for (unsigned l = 0; l < kPadLayers; ++l) {
            const bool disableLayer = (((upd >> l) & 1u) != 0);
            plan.layers[l].active = disableLayer ? false : padCurActive[l];
            plan.layers[l].updated = disableLayer;
            plan.layers[l].geom = padCurGeom[l];
            plan.layers[l].video = padCurVideo[l];
            plan.layers[l].scaled = plan.layers[l].active && curScaled[l];
        }
        if (!padPlanRoute(plan)) return false;
    } else if (!plan.blank) {
        for (unsigned l = 0; l < kPadLayers; ++l) {
            if (!plan.layers[l].active || !plan.layers[l].updated) continue;
            // Video was validated with the real plane sizes in padExtractSwap.
            if (plan.layers[l].video.enabled()) continue;
            OSObject *ls = plan.layers[l].surface;
            IOMemoryDescriptor *memory = ls ? native_legacy_surface_descriptor(ls) : nullptr;
            const uint32_t format = ls ? native_legacy_surface_format(ls) : 0;
            const uint32_t planes = ls ? native_legacy_surface_planes(ls) : 0;
            const uint64_t surfW = ls ? native_legacy_surface_width(ls) : 0;
            const uint64_t surfH = ls ? native_legacy_surface_height(ls) : 0;
            const uint64_t stride = padSurfaceStride(ls);
            const uint64_t alloc = ls ? native_legacy_surface_allocation(ls) : 0;
            const PadScanGeom &g = plan.layers[l].geom;
            const uint32_t reqW = plan.singleFull ? width : (g.sx + g.sw);
            const uint32_t reqH = plan.singleFull ? height : (g.sy + g.sh);
            const bool fmtOk = plan.singleFull ? (nativeScanoutFormat(format, planes) &&
                (format != 0x6c313072u || (stride <= 0xffff && !(stride & 3) && memory && memory->getLength() <= 16384ull * 4096))) :
                (nativeDirectRgb(format, planes) && stride <= 0xffff && !(stride & 3) &&
                 stride * reqH <= UINT32_MAX && memory && memory->getLength() <= 16384ull * 4096);
            if (!ls || surfW < reqW || surfH < reqH || !fmtOk ||
                !memory || !memory->metaCast("IOMemoryDescriptor") ||
                !(native_legacy_surface_bounds(reqW, reqH, stride, alloc, memory->getLength()) && caiHalfFits(format, reqW, reqH, stride, alloc, memory->getLength()))) {
                return false;
            }
        }
    }
    bool noNewerValidated=false;
    addValidated(request,&plan,&noNewerValidated);
    if (noNewerValidated) padRememberValidated(plan);
    stat(0);
    note(1, -1, request);
    return true;
}
bool padTryMultiLayerSwap(const OriginalLegacySwapRequest *request, const PadSwapPlan &plan) {
    __atomic_fetch_add(&opd2404_dpu_detach_stats[44], 1u, __ATOMIC_RELAXED);
    if (!gpuBypass && !native_legacy_prepare_scanout()) {
        opd2404_dpu_detach_stats[45] = 1u;
        native_legacy_transfer_observed(kIOReturnNotReady, request, 0);
        padUpdateLiveDiag(21u);
        return true;
    }
    const bool dpuReady = padInitialize();
    if (!dpuReady || !padUseSlots || padBlanked) {
        opd2404_dpu_detach_stats[45] = 2u | ((dpuReady ? 1u : 0u) << 8) | ((padUseSlots ? 1u : 0u) << 9) | ((padBlanked ? 1u : 0u) << 10);
        native_legacy_transfer_observed(kIOReturnNotReady, request, 0);
        padUpdateLiveDiag(22u);
        if (padBlanked) finishTransfer(request, true);
        return true;
    }
    int slots[kPadLayers] = {-1, -1, -1, -1};
    unsigned strides[kPadLayers]{};
    PadScanGeom geoms[kPadLayers]{};
    pad_dpu::Video video[kPadLayers]{};
    uint32_t fmts[kPadLayers]{};
    uint8_t trs[kPadLayers]{};
    uint8_t flips[kPadLayers]{};
    for (unsigned l = 0; l < kPadLayers; ++l) flips[l] = plan.layers[l].flip;
    IOMemoryMap *views[kPadLayers]{};
    bool active[kPadLayers]{};
    for (unsigned l=0; l<kPadLayers; ++l) active[l] = plan.layers[l].active;
    const uint64_t mappingStart = nowUs();
    uint64_t cleanUsTotal = 0;
    bool ok = true;
    uint32_t failCode = 0;
    for (unsigned l = 0; l < kPadLayers && ok; ++l) {
        if (!active[l]) continue;
        if (!plan.layers[l].updated) {
            const int prevSlot = (l == 0) ? shownSlot : l == 1 ? padShownSlot1 : padExtraShown[l-2];
            IOMemoryMap *prevView = (l == 0) ? padShownView : l == 1 ? padShownView1 : padExtraView[l-2];
            if (!padCurActive[l] || prevSlot < 0 || !prevView) {
                active[l] = false;
                continue;
            }
            slots[l] = prevSlot;
            strides[l] = padCurStride[l];
            geoms[l] = padCurGeom[l];
            video[l] = padCurVideo[l];
            fmts[l] = padCurFormat[l];
            trs[l] = padCurTransfer[l];
            flips[l] = padCurFlip[l];
            prevView->retain();
            views[l] = prevView;
            continue;
        }
        OSObject *surf = plan.layers[l].surface;
        IOMemoryDescriptor *mem = native_legacy_surface_descriptor(surf);
        const auto &v = plan.layers[l].video;
        video[l] = v;
        const uint64_t st = v.enabled() ? v.yPitch : padSurfaceStride(surf);
        const uint64_t alloc = native_legacy_surface_allocation(surf);
        const PadScanGeom &g = plan.layers[l].geom;
        if (g.sx > UINT32_MAX - g.sw || g.sy > UINT32_MAX - g.sh) {
            failCode = 4u | (l << 8);
            ok = false;
            break;
        }
        const uint32_t reqW = g.sx + g.sw, reqH = g.sy + g.sh;
        const uint32_t lFmt = native_legacy_surface_format(surf);
        const uint32_t lPlanes = native_legacy_surface_planes(surf);
        fmts[l] = v.enabled() ? 0u : lFmt;
        trs[l] = v.enabled() ? v.transfer : padReadTransfer(surf, lFmt);
        if (!mem || !mem->metaCast("IOMemoryDescriptor") ||
            (!v.enabled() && !nativeDirectRgb(lFmt, lPlanes)) ||
            st > 0xffff || (st & 3) || st * reqH > UINT32_MAX ||
            native_legacy_surface_width(surf) < reqW || native_legacy_surface_height(surf) < reqH ||
            (v.enabled() ? (v.bytes > alloc || alloc > mem->getLength()) :
              !(native_legacy_surface_bounds(reqW, reqH, st, alloc, mem->getLength()) && caiHalfFits(lFmt, reqW, reqH, st, alloc, mem->getLength())))) {
            failCode = 4u | (l << 8);
            ok = false;
            break;
        }
        noteSurface(surf, mem);
        const int slot = directSlot(surf, mem);
        if (slot < 0) { failCode = 5u | (l << 8); ok = false; break; }
        if (g.scaled()) {
            padDpuPerf.scaledFormat=native_legacy_surface_format(surf);
            padDpuPerf.scaledWidth=g.sw;
            padDpuPerf.scaledHeight=g.sh;
            padDpuPerf.scaledPitch=unsigned(st);
        }
        padAllocating |= 1u << slot;
        if (padSlotUbwc[slot].active && (v.enabled() || !padQuerySlotUbwc(slot, unsigned(st), g).active)) {
            failCode = 8u | (l << 8);
            ok = false;
            break;
        }
        IOMemoryMap *view = padMapSource(mem, true);
        if (!view || !view->getVirtualAddress() || view->getLength() < alloc) {
            OSSafeReleaseNULL(view);
            failCode = 6u | (l << 8);
            ok = false;
            break;
        }
        const uint64_t began = nowUs();
        if (!padSlotCompMem[slot]) {
            uintptr_t cleanAddr = view->getVirtualAddress();
            unsigned cleanLen;
            uint64_t fullViewLen = 0;
            if (v.enabled()) {
                cleanLen = v.bytes;
            } else {
                // A valid positive crop ends at st * reqH. A larger UBWC
                // extent cannot affect either the starting row or its length.
                if (st && g.sh && uint64_t(g.sy) + g.sh <= reqH) {
                    cleanAddr += static_cast<uintptr_t>(uint64_t(g.sy) * st);
                    cleanLen = static_cast<unsigned>(uint64_t(g.sh) * st);
                } else {
                    cleanLen = static_cast<unsigned>(st * reqH);
                    fullViewLen = view->getLength();
                }
            }
            padCleanDirectScanout(request, slot, directSlots[slot].physical, cleanAddr, cleanLen, fullViewLen);
        }
        cleanUsTotal += nowUs() - began;
        slots[l] = slot;
        caiImported(fmts[l],st);
        strides[l] = static_cast<unsigned>(st);
        geoms[l] = g;
        views[l] = view;
    }
    padAllocating = 0;
    opd2404_source_views[2] = static_cast<uint32_t>(nowUs() - mappingStart);
    opd2404_source_views[3] = static_cast<uint32_t>(cleanUsTotal);
    PadUbwcScanInfo candUbwc[kPadLayers]{};
    for (unsigned l = 0; l < kPadLayers; ++l) {
        if (ok && active[l] && slots[l] >= 0) {
            candUbwc[l] = plan.layers[l].updated ? padQuerySlotUbwc(slots[l], strides[l], geoms[l])
                                                 : padCurUbwcInfo[l];
        }
    }
    pad_dpu::rm::LayerCaps rmCaps[kPadLayers]{};
    padBuildRmCaps(active, geoms, video, candUbwc, fmts, trs, flips, rmCaps);
    pad_dpu::rm::Plan route{};
    if (ok && !pad_dpu::rm::allocate(active, geoms, video, rmCaps, !opd2404_dpu_rm_dp_active(),
                                     padVig1OutXy == 750u, route)) ok = false;
    if (ok && !route.activeMask) {
        for (auto &view : views) OSSafeReleaseNULL(view);
        padDraw(nullptr, 0, 0, false);
        native_legacy_frame_observed(1, 0, 0, 0, 0, 0);
        stat(8);
        note(8, -1, request);
        padSubmit(request);
        return true;
    }
    if (!ok) {
        padDpuCount(padDpuPerf.rejects);
        opd2404_dpu_detach_stats[45] = failCode ? failCode : 7u;
        for (auto &view : views) OSSafeReleaseNULL(view);
        native_legacy_transfer_observed(kIOReturnNoMemory, request, 0);
        finishTransfer(request, true);
        return true;
    }
    // v521: Route all multi-layer updates through padSubmitLayers() so CTL_FLUSH (0x16018)
    // is never left armed across finishTransfer() while the next swap programs SSPP/LM regs.
    OSSafeReleaseNULL(padNextView);
    OSSafeReleaseNULL(padNextView1);
    padNextView = views[0];
    padNextView1 = views[1];
    countFormat(5);
    for (unsigned j=0; j<2; ++j) {
        OSSafeReleaseNULL(padExtraNext[j]);
        padExtraNext[j] = views[2+j];
    }
    padSubmitLayers(request, active, slots, strides, geoms, video, plan, route, fmts, trs, flips);
    return true;
}
static void padPoll(OSObject *owner, IOTimerEventSource *) {
    auto *self = static_cast<NativeLegacyDisplay *>(owner);
    uint64_t edge = 0, cont = 0;
    if (self->padPending && self->padPendingIrqEdge) {
        uint64_t elapsedNs = 0;
        const uint64_t now = mach_absolute_time();
        if (now >= self->padPendingIrqEdge)
            absolutetime_to_nanoseconds(now - self->padPendingIrqEdge, &elapsedNs);
        if (elapsedNs <= 350000ull) {
            edge = self->padPendingIrqEdge;
            cont = self->padPendingIrqCont;
        }
        self->padPendingIrqEdge = 0;
        self->padPendingIrqCont = 0;
    }
    if (!edge) {
        if (self->padPending && self->caiPhase.pending) cai_timing::note(cai_timing::PhasePoll);
        if (self->padPending && self->padVblankSource && self->padVblankMisses < 2)
            ++self->padVblankMisses;
    }
    self->padLatch(edge, cont);
}
void padLatch(uint64_t irqEdge=0,uint64_t irqCont=0) {
    if (!padPending) return;
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time() - padStart, &ns);
    const unsigned frame[] = {padRead(0x360ac), padRead(0x370ac)};
    if ((padRead(0x16018) & padLastFlushMask) || frame[0] == padFrame[0] || frame[1] == padFrame[1]) {
        caiPhase.first=false;
        if (ns > 50000000 && !padLate) { ++opd2404_flip_stats[3]; padLate = true; }
        // Re-arm the latched register bank without changing either page
        // table. A stale IRQ or one advancing half cannot retire a frame.
        if (padLate && !padRecoveryStage) {
            padRecoveryStage = 1;
            padDpuCount(padDpuPerf.retries);
            __asm__ volatile("dsb sy" ::: "memory");
            padWrite(0x16018, padLastFlushMask);
            __asm__ volatile("dsb sy" ::: "memory");
            padFrame[0] = frame[0];
            padFrame[1] = frame[1];
        } else if (ns > 120000000 && padRecoveryStage == 1 && padDsiHost[0] && padDsiHost[1]) {
            padRecoveryStage = 2;
            padApplyPeriods(*padTiming(padActivePanelHz));
            padLastFlushMask |= 1u << 31;
            padWrite(0x16018, padLastFlushMask);
            __asm__ volatile("dsb sy" ::: "memory");
            padFrame[0] = frame[0];
            padFrame[1] = frame[1];
        } else if (ns > 250000000 && padRecoveryStage < 3) {
            padRecoveryStage = 3;
            padDpuCount(padDpuPerf.stuck);
            padUpdateLiveDiag(31u);
        }
        unsigned retryUs = padLate ? 16000 : 200;
        bool tightIrqRetry = false;
        if (!padLate && irqEdge) {
            // Preserve the hardware VBlank edge across the brief VFP / dual-DSI
            // settle window so we release scanout immediately instead of falling
            // back to a 150-200 us polling miss.
            padPendingIrqEdge = irqEdge;
            padPendingIrqCont = irqCont;
            const unsigned left = padRead(0x360b0) & 0xffff;
            const unsigned right = padRead(0x370b0) & 0xffff;
            const unsigned earlier = left < right ? left : right;
            const unsigned later = left > right ? left : right;
            const unsigned activeLines = padTiming(padActivePanelHz)->lines();
            const unsigned frameUs = (1000000u + padActivePanelHz / 2) / padActivePanelHz;
            if (left && right && later < activeLines && later - earlier <= 16) {
                const unsigned untilUs = (activeLines - later) * frameUs / activeLines;
                if (untilUs <= 1000) {
                    retryUs = untilUs + 15u;
                    if (retryUs < 20u) retryUs = 20u;
                    else if (retryUs > 120u) retryUs = 120u;
                    tightIrqRetry = true;
                } else {
                    retryUs = untilUs > 4000 ? 3200 : untilUs - 800;
                }
            } else {
                retryUs = 25u;
                tightIrqRetry = true;
            }
        } else if (!padLate && frame[0] == padFrame[0] && frame[1] == padFrame[1] &&
            opd2404_panel_mode[1] == 120) {
            // Use the current FDT timing on both links. Sleep through the
            // middle of a scan instead of waking the IOKit loop every 200 us.
            const unsigned left = padRead(0x360b0) & 0xffff;
            const unsigned right = padRead(0x370b0) & 0xffff;
            const unsigned later = left > right ? left : right;
            const unsigned activeLines = padTiming(padActivePanelHz)->lines();
            const unsigned frameUs = (1000000u + padActivePanelHz / 2) / padActivePanelHz;
            if (left && right && later < activeLines &&
                later - (left < right ? left : right) <= 16) {
                const unsigned untilUs = (activeLines - later) * frameUs / activeLines;
                if (untilUs > 1000) retryUs = untilUs > 4000 ? 3200 : untilUs - 800;
            }
        }
        if (!tightIrqRetry && retryUs==200 && caiPhase.pending && !padChangingMode && !padCanceled && !padBlanked) {
            const uint64_t now=mach_absolute_time(), margin=caiPhase.period/8;
            if (now+margin>=caiPhase.pending && now<=caiPhase.pending+margin)
                retryUs=150;
        }
        padTimer->setTimeoutUS(retryUs);
        return;
    }
    padPendingIrqEdge = 0;
    padPendingIrqCont = 0;
    // The hardware edge already completed this swap. Cancel only its timer,
    // before finishTransfer can synchronously arm one for a new request.
    if (irqEdge && padTimer) padTimer->cancelTimeout();
    padWatchLatch(false);
    if(caiLayout.enabled==1) caiLayout.commit(padCanceled,
        caiNextPanel && pendingSlot>=0 && padNextView && caiNextTurn!=caiShownTurn);
    if(caiNextPanel && !padCanceled && pendingSlot>=0 && padNextView) {
        if(caiNextTurn!=caiShownTurn || caiNextMounted!=caiShownMounted)
            IOLog("cai-facing: turned=%u mounted=%u checked=1\n",unsigned(caiNextTurn),unsigned(caiNextMounted));
        if(!caiHasOwner && caiNextTurn) {
            caiHasOwner=true;

        }
        caiShownMounted=caiNextMounted;
        caiShownBoot=caiNextBoot;
        caiShownTurn=caiNextTurn;
        __atomic_store_n(&cai_panel_turn,uint32_t(caiShownTurn),__ATOMIC_RELEASE);
    }
    if(!caiNextPanel && !padCanceled && !caiHasOwner) caiShownMounted=false;
    caiNextPanel=false;
    if (padRecoveryStage) padDpuCount(padDpuPerf.rescued);
    padShadowFlushMask = 0u;
    padTailShown = padNextTail;
    shownSlot = pendingSlot;
    pendingSlot = -1;
    padShownSlot1 = padPendingSlot1;
    padPendingSlot1 = -1;
    padCurActive[0] = padNextActive[0];
    padCurActive[1] = padNextActive[1];
    padCurGeom[0] = padNextGeom[0];
    padCurGeom[1] = padNextGeom[1];
    padCurStride[0] = padNextStride;
    padCurStride[1] = padNextStride1;
    padCurUbwcInfo[0] = padNextUbwcInfo[0];
    padCurUbwcInfo[1] = padNextUbwcInfo[1];
    padCurUbwc = padNextUbwc;
    padCurBg = padNextBg;
    OSSafeReleaseNULL(padShownView);
    padShownView = padNextView;
    padNextView = nullptr;
    OSSafeReleaseNULL(padShownView1);
    padShownView1 = padNextView1;
    padNextView1 = nullptr;
    for (unsigned l=0; l<kPadLayers; ++l) {
        padCurVideo[l] = padNextVideo[l];
        padCurFormat[l] = padNextFormat[l];
        padCurTransfer[l] = padNextTransfer[l];
        padCurFlip[l] = padNextFlip[l];
        if (l < 2) continue;
        const unsigned j=l-2;
        padExtraShown[j] = padExtraPending[j];
        padExtraPending[j] = -1;
        padCurActive[l] = padNextActive[l];
        padCurGeom[l] = padNextGeom[l];
        padCurStride[l] = padExtraStride[j];
        padCurUbwcInfo[l] = padNextUbwcInfo[l];
        OSSafeReleaseNULL(padExtraView[j]);
        padExtraView[j] = padExtraNext[j];
        padExtraNext[j] = nullptr;
    }
    const bool anyDirect = shownSlot >= 0 || padShownSlot1 >= 0 || padExtraShown[0] >= 0 || padExtraShown[1] >= 0;
    const bool probes = padSwapProbesEnabled();
    const bool sample = probes && anyDirect &&
        (__atomic_load_n(&opd2404_direct_latches, __ATOMIC_RELAXED) & 63u) == 0;
    if (sample && !padCurUbwc && !padCurVideo[0].enabled() &&
        padCurFormat[0] != 0x52476841u && padShownView && padCurStride[0] >= 12000 &&
        padShownView->getLength() >= uint64_t(padCurStride[0]) * 2060ULL) {
        const auto *base = reinterpret_cast<const uint8_t *>(padShownView->getVirtualAddress());
        const unsigned st = padCurStride[0];
        padDpuDiag.pixMeta[2] = st;
        padDpuDiag.pixMeta[3] = static_cast<uint32_t>(padShownView->getLength());
        auto rdPix = [&](unsigned x, unsigned y) -> uint32_t {
            uint32_t v = 0;
            memcpy(&v, base + uint64_t(y) * st + uint64_t(x) * 4u, 4);
            return v;
        };
        padDpuDiag.pixels[0] = rdPix(1500, 100);
        padDpuDiag.pixels[1] = rdPix(1500, 500);
        padDpuDiag.pixels[2] = rdPix(1500, 1059);
        padDpuDiag.pixels[3] = rdPix(1500, 1060);
        padDpuDiag.pixels[4] = rdPix(1500, 1500);
        padDpuDiag.pixels[5] = rdPix(1500, 2050);
        padDpuDiag.pixels[6] = rdPix(500, 1500);
        padDpuDiag.pixels[7] = rdPix(2500, 1500);
    }
    const bool simpleSnap = (shownSlot >= 0 && padShownSlot1 < 0 && padShownView && !padCustomMode && !padCurUbwc);
    opd2404_scanout_latched(padTailShown ? padChunkBase : nullptr,
                            simpleSnap ? padCurStride[0] : anyDirect ? UINT32_MAX : padPitch,
                            simpleSnap ? padShownView->getVirtualAddress() : 0);
    if (probes && anyDirect) {
        if (sample) {
            // Stock qcom,sde-off is 0x1000. Preserve all firmware interrupt
            // masks and sticky status while observing the two active INTFs.
            opd2404_dpu_interrupts[0] = padRead(0x1010);
            opd2404_dpu_interrupts[1] = padRead(0x1014);
            opd2404_dpu_interrupts[2] = padRead(0x1008);
            for (unsigned i = 0; i < 2; ++i) {
                const unsigned pixels = padRead(0x36268 + i * 0x1000);
                if (pixels > opd2404_dpu_interrupts[3 + i]) opd2404_dpu_interrupts[3 + i] = pixels;
            }
        }
        __atomic_fetch_add(&opd2404_present_us[0], opd2404_source_views[3], __ATOMIC_RELAXED);
        __atomic_fetch_add(&opd2404_present_us[1], ns / 1000, __ATOMIC_RELAXED);
    }
    // The overlap gate needs the visible count even with history disabled.
    const bool visible = anyDirect && !padBlanked && !padChangingMode && !padCanceled;
    const unsigned hz = opd2404_panel_mode[1] == 120 ? padActivePanelHz : 60;
    if (primary && !probes) {
        if (visible && hz) caiCadence.add(CaiCadence::Visible);
    } else if (primary) {
        auto accepted=[](unsigned i) {
            return __atomic_load_n(&native_adreno_method_stats[i][0],__ATOMIC_RELAXED)-
                   __atomic_load_n(&native_adreno_method_stats[i][1],__ATOMIC_RELAXED);
        };
        // Slot equality is a reuse hint, not a pixel comparison. In-place
        // rendering, imported writes and compositor motion may change content.
        const uint32_t slots=unsigned(shownSlot+1)|(unsigned(padShownSlot1+1)<<8)|
            (unsigned(padExtraShown[0]+1)<<16)|(unsigned(padExtraShown[1]+1)<<24);
        const bool active=__atomic_load_n(&native_touch_contacts,__ATOMIC_RELAXED)!=0;
        if (visible) {
            if (padCurFormat[0]==0x52476841u) {
                padDpuCount(caiFp16[2]);
                if (__atomic_load_n(&padPlaneUse.shown[0],__ATOMIC_ACQUIRE)) padDpuCount(caiFp16[3]);
            }
            uint64_t stamp=0;
            absolutetime_to_nanoseconds(mach_absolute_time(),&stamp);
            if(active && caiLatchNs && stamp>caiLatchNs) {
                const auto delta=stamp-caiLatchNs;
                padDpuCount(caiGaps[delta<8500000?0:delta<16500000?1:delta<25000000?2:delta<50000000?3:4]);
            }
            caiLatchNs=active?stamp:0;
        } else caiLatchNs=0;
        caiCadence.note(visible,active,hz,slots,
            accepted(5)+accepted(19)+accepted(21),frame[0],frame[1]);
    }
    const bool count = anyDirect && !padBlanked && opd2404_panel_mode[1] == 120;
    const bool touching=count && !padCanceled && !padChangingMode && !padLate &&
        !padRecoveryStage && __atomic_load_n(&native_touch_contacts,__ATOMIC_RELAXED);
    // Keep the registry snapshot coherent without acquiring the framebuffer
    // gate in a property callback. No register I/O happens inside this update.
    const uint32_t generation = __atomic_load_n(&padScanoutGeneration, __ATOMIC_RELAXED);
    if (anyDirect) {
        __atomic_store_n(&padScanoutGeneration, generation + 1, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        __atomic_fetch_add(&opd2404_direct_latches, 1u, __ATOMIC_RELAXED);
    }
    if (count) {
        auto record = [](unsigned i) {
            auto *counter = &opd2404_display_cadence[i];
            __atomic_store_n(counter, __atomic_load_n(counter, __ATOMIC_RELAXED) + 1u, __ATOMIC_RELAXED);
        };
        const bool consecutive = padHaveDirectCounter && frame[0] - padLastCounter[0] == 1 &&
                                 frame[1] - padLastCounter[1] == 1;
        // 24A446 has distinct payload sizes for notification queues 0 and 5.
        // Count presence only, under the display gate. Never redirect a sender.
        static_assert(kLegacyVsyncClients==6840);
        const void *client0=nullptr;
        memcpy(&client0,reinterpret_cast<const unsigned char *>(this)+kLegacyVsyncClients-5u*16u,sizeof(client0));
        if (client0) cai_timing::note(cai_timing::Client0);
        if (vsyncWanted()) cai_timing::note(cai_timing::Client5);
        if (touching && caiPhase.contact && padHaveDirectCounter) {
            cai_timing::note(cai_timing::TouchPairs);
            if (!consecutive) {
                cai_timing::note(cai_timing::TouchGaps);
                if (padMeasuredSwap==padPending && padSawReadyFence) {
                    if (padMissStage==BeforeFenceQuery) cai_timing::note(cai_timing::TouchPre);
                    if (padMissStage==WaitingForFence) cai_timing::note(cai_timing::TouchWait);
                }
            }
        }
        auto &streak = opd2404_display_cadence[0];
        streak = consecutive ? streak + 1 : 1;
        if (streak > opd2404_display_cadence[1]) opd2404_display_cadence[1] = streak;
        if (consecutive) record(2);
        else if (padHaveDirectCounter) {
            // padFrame is the register snapshot just before programming both
            // links. The second interval includes programming and IRQ service.
            const bool before = padFrame[0] != padLastCounter[0] || padFrame[1] != padLastCounter[1];
            const bool after = frame[0] - padFrame[0] > 1 || frame[1] - padFrame[1] > 1;
            if (before) {
                const auto stage = padMeasuredSwap == padPending && padSawReadyFence ? padMissStage : MissingSample;
                record(6 + stage);
            }
            if (before && after) record(5);
            else if (before) record(3);
            else if (after) record(4);
        }
        padLastCounter[0] = frame[0]; padLastCounter[1] = frame[1];
    }
    if (anyDirect) __atomic_store_n(&padScanoutGeneration, generation + 2u, __ATOMIC_RELEASE);

    const bool r5Measured = count && !r5Recheck && padMeasuredSwap && padMeasuredSwap == padPending &&
                            padSawReadyFence && caiQueryAt && caiQueryAt <= caiReadyAt &&
                            caiReadyAt <= padStart;
    padHaveDirectCounter = count;
    padMeasuredSwap = nullptr;
    ++opd2404_flip_stats[2];
    // Zero keeps padRecordQueueStats off its validation scan on normal boots.
    if (probes) padLastLatchUs = nowUs();
    const uint64_t observed=mach_absolute_time();
    const bool stamped=count && !padCanceled && !padChangingMode && !padLate &&
        !padRecoveryStage && caiUsePanelTiming() &&
        cai_timing::paired(observed,irqEdge,caiPanelPeriod(),padStart,padLastLatchAbs,
            uint32_t(frame[0]-padFrame[0]),uint32_t(frame[1]-padFrame[1]));
    if (stamped) cai_timing::note(cai_timing::Edge);
    padLastLatchAbs=stamped ? irqEdge : observed;
    if (count && !padCanceled && !padChangingMode && !padLate && !padRecoveryStage &&
        cai_timing::observing(observed)) {
        // Bit 32 distinguishes a paired panel IRQ from CPU observation.
        // Bit 33 marks contact. Bit 34 marks coherent first-query timing.
        const uint64_t flags = (uint64_t(stamped)<<32) | (uint64_t(touching)<<33) |
                               (uint64_t(r5Measured)<<34);
        r5FrameTrace.record(__atomic_load_n(&opd2404_direct_latches,__ATOMIC_RELAXED),
            flags | (r5Measured ? r5PendingProducer : 0u),
            r5Measured ? r5AcceptedUs*1000 : 0,
            r5Measured ? R5FrameTrace::ns(caiQueryAt) : 0,
            r5Measured ? R5FrameTrace::ns(caiReadyAt) : 0,
            R5FrameTrace::ns(padStart), R5FrameTrace::ns(padLastLatchAbs));
    }
    if (count && !padCanceled && !padChangingMode && !padLate && !padRecoveryStage &&
        caiUsePanelTiming() && frame[0]-padFrame[0]==1 && frame[1]-padFrame[1]==1) {
        if (caiPhase.first && !irqEdge) cai_timing::note(cai_timing::PhaseFirst);
        caiPhase.observe(padLastLatchAbs,caiPanelPeriod(),stamped);
        caiPhase.contact=touching;
    } else caiPhase={};
    if (count && caiReadyAt && caiReadyAt<=padStart) {
        cai_timing::elapsed(cai_timing::ProgramNs,caiReadyAt,padStart);
        cai_timing::elapsed(cai_timing::AfterNs,padStart,padLastLatchAbs);
        cai_timing::note(cai_timing::Samples);
    }
    caiReadyAt=0;
    opd2404_flip_stats[4] = static_cast<uint32_t>(ns / 1000);
    auto *request = padPending;
    padPending = nullptr;
    padAutoHzObserveSwap(padLastLatchAbs);
    if (padActiveRequest == request && padFamilyCurrent() == request) {
        const bool queued=pendingSwapRequest()!=nullptr;
        if (queued)
            __atomic_fetch_add(&opd2404_committed_swaps[1], 1, __ATOMIC_RELAXED);
        // 24A446: a second tail queue precedes the ready head. Read only
        // presence under the gate. Never follow, promote or retire its head.
        if (cai_timing::observing(observed)) {
            static_assert(kLegacyCurrentSwap==6720);
            __atomic_fetch_add(&cai_timing::stagedSamples,1ull,__ATOMIC_RELAXED);
            const void *staged=nullptr;
            memcpy(&staged,reinterpret_cast<const unsigned char *>(this)+6744,sizeof(staged));
            if (staged) {
                cai_timing::note(cai_timing::StagedAtLatch);
                if (!queued) cai_timing::note(cai_timing::StagedOnly);
            }
        }
    } else if (padActiveRequest || padCanceled || !isValidated(request) || pendingSwapRequest() != request) {
        if (padActiveRequest)
            __atomic_fetch_add(&opd2404_committed_swaps[2], 1, __ATOMIC_RELAXED);
        padActiveRequest = nullptr;
        transferred = false;
        kickSwapQueue();
        return;
    }
    native_legacy_transfer_observed(kIOReturnSuccess, request, 12000 * padHeight);
    finishTransfer(request,false,stamped ? irqEdge : 0,irqCont);
}
__attribute__((minsize)) void padStop() {
    if (padHzGate) (void)padHzGate->runCommand(nullptr,reinterpret_cast<void *>(uintptr_t(PadEndCapture)));
    padStopPanelMonitor();
    padStopVblank();
    padWbRelease();
    padDscRelease();
    if (padQualified && !padDcsAsleep && padDisplayBusLive()) (void)padRestoreColor(true);
    padStopColor();
    padCancelTimedPresent();
    if (padTimedTimer) {
        if (auto *loop = getWorkLoop()) loop->removeEventSource(padTimedTimer);
        OSSafeReleaseNULL(padTimedTimer);
    }
    if (padTimer) {
        padTimer->cancelTimeout();
        if (padReady) getWorkLoop()->removeEventSource(padTimer);
    }
    if (padReady && !padDcsAsleep && padDisplayBusLive() &&
        (padPending || padTailShown || shownSlot >= 0 || padShownSlot1 >= 0 || padCustomMode)) padProgram(false);
    if (padUseSlots) {
        bool hasPinned = false;
        for (unsigned i=0; i<kDirectSlots; ++i) hasPinned |= padSlotPinned(int(i));
        const bool idle = !hasPinned || padWaitBootLatch();
        if (idle) padWatchLatch(true);
        for (unsigned i = 0; i < kDirectSlots; ++i) {
            auto &slot = directSlots[i];
            if (!slot.memory || (!idle && padSlotPinned(int(i)))) continue;
            if (!native_ufs_dpu_map(i, nullptr, 0)) continue;
            if (padSlotCompMem[i]) {
                padSlotCompMem[i]->complete();
                OSSafeReleaseNULL(padSlotCompMem[i]);
            } else {
                slot.memory->complete();
            }
            OSSafeReleaseNULL(slot.memory);
            OSSafeReleaseNULL(slot.surface);
            padSlotUncached[i] = false;
            padSlotUbwc[i] = {};
            padSlotIosPa0[i] = 0;
            if (&opd2404_set_dpu_scanout_slot) opd2404_set_dpu_scanout_slot(i, 0);
        }
        IOFreeData(directPages, 16384 * sizeof(uint64_t));
        directPages = nullptr;
        padUseSlots = false;
    }
    OSSafeReleaseNULL(padShownView);
    OSSafeReleaseNULL(padNextView);
    OSSafeReleaseNULL(padShownView1);
    OSSafeReleaseNULL(padNextView1);
    padShownSlot1 = padPendingSlot1 = -1;
    padDropExtraLayers();
    padCurActive[0] = padCurActive[1] = false;
    padNextActive[0] = padNextActive[1] = false;
    padValActive[0] = padValActive[1] = false;
    padValScaled[0] = padValScaled[1] = false;
    padClearValidatedPlans();
    padDmaInited = padDma45Inited = padDmaWasActive = padVigWasOnTop = padCustomMode = false;
    padUsedPipeMask = 0xfu; padUsedMrMask = 0u; padCurPlan = {};
    padVigWasUbwc = padDmaWasUbwc = padCurUbwc = padNextUbwc = false;
    padCurUbwcInfo[0] = padCurUbwcInfo[1] = {};
    padNextUbwcInfo[0] = padNextUbwcInfo[1] = {};
    padShadowFlushMask = 0u;
    padPending = nullptr;
    padActiveRequest = nullptr;
    padReady = padQualified = padTried = padTailShown = false;
    padHaveDirectCounter = false;
    caiPhase={};
    padMeasuredSwap = nullptr;
    padBlanked = false;
    padRetryAt = 0;
    opd2404_scanout_latched(nullptr, 0, 0);
    OSSafeReleaseNULL(padTimer);
    if (padPackWorker) {
        thread_call_cancel_wait(padPackWorker);
        thread_call_free(padPackWorker);
        padPackWorker = nullptr;
    }
    for (auto &map : padBacking) { OSSafeReleaseNULL(map); }
    for (auto &entry : padSources) {
        OSSafeReleaseNULL(entry.view);
        entry = {};
    }
    for (unsigned i = 0; i < 2; ++i) {
        OSSafeReleaseNULL(padDsiHostMap[i]);
        padDsiHost[i] = nullptr;
    }
    opd2404_dpu_rm_register_release(nullptr);
    OSSafeReleaseNULL(padDpuMap);
    (void)opd2404_dpu_power_ref(OPD2404_DPU_CLIENT_INTERNAL, false);
    if (padHalfRow) { IOFreeData(padHalfRow, 12000); padHalfRow = nullptr; }
}

    void startDirect() {
        unsigned mode=0;PE_parse_boot_argn("dpu-scanout",&mode,sizeof(mode));
        if(mode<2 || !&native_ufs_dpu_map || !&native_ufs_dpu_state || (native_ufs_dpu_state & 0xffff0000u)!=0x80000000u || !primary)return;
        IODeviceMemory *memory=IODeviceMemory::withRange(0xae01000,0x8f000);
        mdpMap=memory?memory->map(kIOMapAnywhere|kIOMapInhibitCache):nullptr;
        if(memory)memory->release();
        directPages=static_cast<uint64_t *>(IOMallocData(16384*sizeof(uint64_t)));
        IOWorkLoop *loop=getWorkLoop();
        latchTimer=loop?IOTimerEventSource::timerEventSource(this,&NativeLegacyDisplay::latchFired):nullptr;
        fenceTimer=loop?IOTimerEventSource::timerEventSource(this,&NativeLegacyDisplay::fenceFired):nullptr;
        if(!mdpMap || !directPages || !latchTimer || !fenceTimer || loop->addEventSource(fenceTimer)!=kIOReturnSuccess || loop->addEventSource(latchTimer)!=kIOReturnSuccess) {
            OSSafeReleaseNULL(mdpMap);OSSafeReleaseNULL(latchTimer);OSSafeReleaseNULL(fenceTimer);
            if(directPages){IOFreeData(directPages,16384*sizeof(uint64_t));directPages=nullptr;}
            return;
        }
        mdp=reinterpret_cast<volatile uint32_t *>(mdpMap->getVirtualAddress());
        directOn=true;gDirectDisplay=this;
    }
    // The diagnostic screenshot reads the boot memory, which the display no longer scans: draw the surface on screen into it (rows of the
    // visible width) so the picture shows what the panel shows.
    friend void native_legacy_direct_snapshot(void);
    void snapshot() {
        if(!directOn || directBoot || shownSlot<0 || !bootMapping || !shownStride)return;
        IOMemoryDescriptor *source=directSlots[shownSlot].memory;
        PE_Video video={};uint32_t width=0,height=0;getDisplayDimensions(&width,&height);
        if(!source || PE_current_console(&video) || video.v_baseAddr!=bootMapping->getPhysicalAddress() || video.v_width!=width || video.v_height!=height)return;
        uint8_t *out=reinterpret_cast<uint8_t *>(bootMapping->getVirtualAddress());
        for(uint32_t y=0;y<height && uint64_t(y+1)*video.v_rowBytes<=bootMapping->getLength();++y)
            if(source->readBytes(uint64_t(y)*shownStride,out+uint64_t(y)*video.v_rowBytes,uint64_t(width)*4)!=uint64_t(width)*4)return;
    }
    void flip(uint32_t iova,uint32_t stride) {
        shownStride=stride;
        for(uint32_t vig:kVig){mdp[(vig+0x14)/4]=iova;mdp[(vig+0x24)/4]=stride&0xffff;}
        __asm__ volatile("dsb sy" ::: "memory");
        mdp[kCtlFlush/4]=0x3;
        __asm__ volatile("dsb sy" ::: "memory");
    }
    // The slot that holds this surface, mapping it into a free one (never the one on screen or the one waiting to latch) the first time.
    int directSlot(OSObject *surface,IOMemoryDescriptor *memory) {
        __atomic_fetch_add(&opd2404_dpu_detach_stats[48],1u,__ATOMIC_RELAXED);
        ++directClock;
        int pick=-1;
        // A live compressed producer must keep its layout across a policy toggle.
    // The sysctl controls creation of new UBWC surfaces in the Metal driver.
    for (unsigned k = 0; k < kDirectSlots; ++k) {
        if (directSlots[k].surface == surface && directSlots[k].memory == memory) {
            const bool match = !&opd2404_ubwc_companion_matches ||
                opd2404_ubwc_companion_matches(padSlotIosPa0[k], padSlotCompMem[k], padSlotUbwc[k].active);
            if (match) { directSlots[k].used = directClock; return int(k); }
            directSlots[k].used = 0;
        }
    }
        for(unsigned k=0;k<kDirectSlots;++k) {
            if(padSlotPinned(int(k)))continue;
            if(pick<0 || !directSlots[k].surface || (directSlots[pick].surface && directSlots[k].used<directSlots[pick].used))pick=int(k);
        }
        if(pick<0){opd2404_dpu_detach_stats[49]=1;return -1;}
        DirectSlot &slot=directSlots[pick];
        if(slot.surface) {
            if (!native_ufs_dpu_map(unsigned(pick),nullptr,0)) { opd2404_dpu_detach_stats[49]=2; return -1; }
            padSlotUncached[pick] = false; padSlotUbwc[pick] = {}; padSlotIosPa0[pick] = 0;
            if (&opd2404_set_dpu_scanout_slot) opd2404_set_dpu_scanout_slot(unsigned(pick), 0);
            if (padSlotCompMem[pick]) { padSlotCompMem[pick]->complete(); OSSafeReleaseNULL(padSlotCompMem[pick]); }
            else { slot.memory->complete(); }
            OSSafeReleaseNULL(slot.memory);OSSafeReleaseNULL(slot.surface);
            native_legacy_direct[6]=native_legacy_direct[6]+1;
        }
        if (memory->getLength() > 16384ull * 4096 || memory->prepare() != kIOReturnSuccess) {
        opd2404_dpu_detach_stats[49] = 3; opd2404_dpu_detach_stats[50] = uint32_t(memory->getLength());
        native_legacy_direct[2] = native_legacy_direct[2] + 1; return -1;
    }
    IOByteCount iosSeg0Len = 0;
    const uint64_t iosPa0 = memory->getPhysicalSegment(0, &iosSeg0Len, kIOMemoryMapperNone);
    IOMemoryDescriptor *compMem = nullptr;
    PadUbwcScanInfo slotUbwc{};
    if (iosPa0 && &opd2404_retain_ubwc_companion &&
        opd2404_retain_ubwc_companion(iosPa0, &compMem, &slotUbwc.totalBytes,
            &slotUbwc.pixelOffset, &slotUbwc.pixelPitch, &slotUbwc.flagPitch)) {
        if (compMem) {
            if (compMem->getLength() <= 16384ull * 4096 && compMem->getLength() >= uint64_t(slotUbwc.totalBytes)) {
                slotUbwc.active = true;
            } else {
                compMem->complete();
                OSSafeReleaseNULL(compMem);
                memory->complete();
                return -2;
            }
        } else if (memory->getLength() >= uint64_t(slotUbwc.totalBytes)) {
            slotUbwc.active = true;
        } else {
            memory->complete();
            return -2;
        }
    } else if (iosPa0 && &opd2404_query_ubwc_surface &&
               opd2404_query_ubwc_surface(iosPa0, nullptr, nullptr, nullptr, nullptr)) {
        memory->complete();
        return -2;
    }
    IOMemoryDescriptor *scanMem = compMem ? compMem : memory;
    if (compMem) memory->complete();
        unsigned count=0;bool ok=true;
        for (IOByteCount offset = 0; offset < scanMem->getLength() && ok;) {
        IOByteCount length = 0;
        const addr64_t pa = scanMem->getPhysicalSegment(offset, &length, kIOMemoryMapperNone);
        if (!pa || (pa & 0xfff) || !length || (length < scanMem->getLength() - offset && (length & 0xfff))) { ok = false; break; }
        for (IOByteCount at = 0; at < length && offset + at < scanMem->getLength(); at += 4096) directPages[count++] = pa + at;
        offset += length;
    }
        const uint32_t iova=ok?native_ufs_dpu_map(unsigned(pick),directPages,count):0;
        if(!iova){opd2404_dpu_detach_stats[49]=ok?6u:5u;opd2404_dpu_detach_stats[50]=(count<<8)|uint32_t(pick&0xff);if(compMem){compMem->complete();OSSafeReleaseNULL(compMem);}else memory->complete();native_legacy_direct[2]=native_legacy_direct[2]+1;return slotUbwc.active ? -2 : -1;}
        surface->retain();memory->retain();
        slot={surface,memory,iova,directClock,directPages[0]};
        padSlotCompMem[pick] = compMem;
        padSlotUbwc[pick] = slotUbwc;
        padSlotIosPa0[pick] = iosPa0;
        padSlotMid[pick] = directPages[count / 2]; padSlotLast[pick] = directPages[count - 1];
        padSlotPages[pick] = count;
        padSlotMapping[pick] = __atomic_add_fetch(&padMappingSerial,1ull,__ATOMIC_RELAXED);
        if (&opd2404_set_dpu_scanout_slot) opd2404_set_dpu_scanout_slot(unsigned(pick), iosPa0);
        padSlotUncached[pick] = &opd2404_pages_uncached && opd2404_pages_uncached(directPages, count);
        native_legacy_direct[1]=native_legacy_direct[1]+1;
        return pick;
    }
    // A provider's failed query is not completion. Poll without blocking the display work loop;
    // a slow GPU leaves the previous frame on screen until completion or family cancellation.
    bool traceGpuComplete=false;
    bool gpuWrote(const OriginalLegacySwapRequest *request) {
        traceGpuComplete=false;
        // gpuTraceEvent takes its arguments by value. Guard traceId before
        // disabling interrupts and acquiring the validation lock.
        const bool tracing = &native_gpu_trace_enabled && native_gpu_trace_enabled();
        if(fenceFor!=request) {
            padForgetSwapFence(fenceFor);
            fenceFor=request;fenceTarget=0;fenceSince=0;fenceCaptured=false;fenceSlow=false;
        }
        uint32_t submitted=0,retired=0,detail[3]={0,0,4};
        // Preserve the CPU-only backend when no GPU fence interface is linked.
        if(!&native_adreno_fences_detail && !&native_adreno_fences) {
            if (tracing) gpuTraceEvent(GpuTraceDisplayFence,0,traceId(request),0,0,0,0,0,0,0,4);
            return true;
        }
        const int hardware = padQuerySwapFences(request,&submitted,&retired);
        if (!fenceSince && !wbWaitSince && padMeasuredSwap==request && cai_timing::observing(caiQueryAt)) {
            cai_timing::elapsed(cai_timing::FirstCheckNs,caiQueryAt,mach_absolute_time());
            cai_timing::note(cai_timing::FirstChecks);
            if (!hardware) cai_timing::note(cai_timing::FirstBusy);
            if (hardware==1 && int32_t(submitted-retired)>0) cai_timing::note(cai_timing::FirstPending);
        }
        if (hardware < 0) { padForgetSwapFence(request); return true; }
        const bool known = hardware == 1;
        // A busy initial query can start the timer before a target is known.
        const bool firstGpuWait = known && !fenceCaptured;
        if (firstGpuWait) {
            fenceTarget=submitted;fenceCaptured=true;
        }
        const bool ready = known && int32_t(retired-fenceTarget)>=0;
        if (!ready) {
            if(!fenceSince) {fenceSince=mach_absolute_time();native_legacy_direct[9]=native_legacy_direct[9]+1;stat(6);note(2,-1,request);}
            uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time()-fenceSince,&ns);
            if(ns>=250000000ull && !fenceSlow) {
                if (tracing) gpuTraceEvent(GpuTraceDisplayFence,0,traceId(request),2,fenceTarget,submitted,retired,ns,detail[0],detail[1],detail[2]);
                native_legacy_direct[12]=native_legacy_direct[12]+1;
                fenceSlow=true;
            }
            if (tracing) gpuTraceEvent(GpuTraceDisplayFence,0,traceId(request),known?3:4,fenceTarget,submitted,retired,ns,detail[0],detail[1],detail[2]);
            if (!padWaitForGpu(request, fenceCaptured, fenceTarget, submitted, retired)) {
                if (known && padUseSlots && opd2404_panel_mode[1] == 120 && ns < 17000000 &&
                    (ns >= 1000000 || (firstGpuWait && cai_timing::highRefresh(padActivePanelHz) &&
                                       __atomic_load_n(&native_touch_contacts,__ATOMIC_RELAXED))))
                    opd2404_display_fence_wait();
                return false;
            }
        }
        padMarkReadyFence(request);
        if (ready && fenceSince) padEndGpuWait(); // inline completion already claimed its ticket
        traceGpuComplete=true;
        if (tracing) gpuTraceEvent(GpuTraceDisplayFence,0,traceId(request),1,fenceTarget,submitted,retired,0,detail[0],detail[1],detail[2]);
        if(fenceSince)note(3,-1,request);
        lastFenceWaitUs=0;
        if(fenceSince) {
            uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time()-fenceSince,&ns);
            const uint32_t us=uint32_t(ns/1000);
            lastFenceWaitUs=us;
            native_legacy_direct[10]=native_legacy_direct[10]+us;
            if(us>native_legacy_direct[11])native_legacy_direct[11]=us;
            if(us>=8000)native_legacy_direct[13]=native_legacy_direct[13]+1;
        }
        fenceFor=nullptr;fenceSince=0;fenceTarget=0;fenceCaptured=false;fenceSlow=false;return true;
    }
    static void fenceFired(OSObject *owner,IOTimerEventSource *) {static_cast<NativeLegacyDisplay *>(owner)->fenceTick();}
    void fenceTick() {
    if (padPending) return;
    if (wbWaitFor && wbWaitSince) {
        if (!isValidated(wbWaitFor) || pendingSwapRequest() != wbWaitFor) {
            wbWaitFor = nullptr; wbWaitSince = 0;
            if (!gpuRequest && !latchRequest) {
                transferred = false;
                padUpdateLiveDiag(15u);
                kickSwapQueue();
            }
            return;
        }
        transferred = false;
        padUpdateLiveDiag(14u);
        kickSwapQueue();
        return;
    }
    if (!fenceFor || !fenceSince || !isValidated(fenceFor) || pendingSwapRequest() != fenceFor) {
        padDeferredFence = nullptr;
        padReleaseReservations();
        padEndGpuWait();
        fenceFor = nullptr; fenceSince = 0; fenceCaptured = false; fenceSlow = false;
        if (!gpuRequest && !latchRequest) {
            transferred = false;
            padUpdateLiveDiag(15u);
            kickSwapQueue();
        }
        return;
    }
    transferred=false;
    padUpdateLiveDiag(14u);
    kickSwapQueue();
}
    static void latchFired(OSObject *owner,IOTimerEventSource *) {static_cast<NativeLegacyDisplay *>(owner)->latchTick();}
    void latchTick() {
        if(!latchRequest)return;
        uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time()-latchStart,&ns);
        const uint32_t flush=mdp[kCtlFlush/4];
        gpuTraceEvent(GpuTraceDisplayLatch,0,traceId(latchRequest),flush,ns,shownSlot,pendingSlot);
        const bool pending=(flush&0x3)!=0, late=ns>=50000000ull;
        if(pending && !late){latchTimer->setTimeoutUS(500);return;}
        if(late)native_legacy_direct[3]=native_legacy_direct[3]+1;
        if(phase1) {
            const uint64_t confirmNow = nowUs();
            const unsigned rate = vsyncHz ? vsyncHz : native_legacy_refresh_hz();
            const uint16_t hz16 = rate <= 240 ? (uint16_t)rate : 0;
            uint8_t recFlags = pendingDigestFlags;
            bool distinct = false;
            {
                Phase1Write update;
                obsInc(pending?3:late?16:2);
                if(pending) {
                    recFlags |= (1u << 2); // timeout(pending)
                    if(late) recFlags |= (1u << 1);
                    lastConfirmedLatchUs=0;
                } else {
                    if(late) recFlags |= (1u << 1);
                    const bool firstConfirm = !hasPrevConfirmedHash;
                    if(firstConfirm) recFlags |= (1u << 3);
                    const bool readErr = (pendingDigestFlags & (1u << 4)) != 0;
                    distinct = !readErr && (firstConfirm || (pendingContentHash != prevConfirmedHash));
                    if(distinct) {
                        recFlags |= (1u << 0); // distinct_content
                        ++obsContentGen;
                        obsInc(35);
                        obsSet(36, obsContentGen);
                        prevConfirmedHash = pendingContentHash;
                        hasPrevConfirmedHash = true;
                    } else if(!readErr) {
                        obsInc(38);
                    }
                    obsSet(37, confirmNow);
                    confirmObservedLatch(confirmNow);
                }
            }
            if(gPhase1LatchLock && gPhase1LatchRing) {
                Phase1DisplayLatchRecord rec = {};
                rec.latch_confirm_us = confirmNow;
                rec.flip_submit_us = pendingFlipSubmitUs;
                rec.validated_us = obsValidatedUs;
                rec.content_hash64 = pendingContentHash;
                rec.content_gen = obsContentGen;
                rec.obs5_frame_id = pendingObs5FrameId;
                rec.fence_wait_us = pendingFenceWaitUs;
                rec.vsync_hz = hz16;
                rec.slot = (pendingSlot >= 0 && pendingSlot < 255) ? (uint8_t)pendingSlot : 0xFFu;
                rec.flags = recFlags;
                IOLockLock(gPhase1LatchLock);
                gPhase1LatchRing[gPhase1LatchWritten % kPhase1LatchRingCap] = rec;
                ++gPhase1LatchWritten;
                const uint64_t dropped = gPhase1LatchWritten > kPhase1LatchRingCap ? gPhase1LatchWritten - kPhase1LatchRingCap : 0;
                IOLockUnlock(gPhase1LatchLock);
                obsSet(39, dropped);
            }
        }
        const uint32_t us=uint32_t(ns/1000);
        if(us>native_legacy_direct[4])native_legacy_direct[4]=us;
        native_legacy_direct[5]=native_legacy_direct[5]+us;
        shownSlot=pendingSlot;pendingSlot=-1;
        stat(10);note(5,shownSlot,latchRequest);
        const OriginalLegacySwapRequest *request=latchRequest;latchRequest=nullptr;
        finishTransfer(request,true);
    }
    // Back to the boot loader's memory (the blank frame and the copy are drawn there).
    void directToBoot() {
        if(!directOn || directBoot)return;
        if(phase1)lastConfirmedLatchUs=0;
        flip(kBootIova,kBootStride);directBoot=true;shownSlot=-1;
        native_legacy_direct[8]=native_legacy_direct[8]+1;
    }
    bool vsyncWanted() const {
        const void *head=nullptr;memcpy(&head,reinterpret_cast<const unsigned char *>(this)+kLegacyVsyncClients,sizeof(head));return head;
    }
    // Keep the software watchdog while a swap, fence or capture is outstanding.
    // A PM request alone is insufficient: the physical transition can fail.
    bool padIdleStandby() const {
        return padBlanked && padDcsAsleep && !padChangingMode && !transferred &&
            !padPending && !padActiveRequest && !padTimedRequest && !padDeferredFence &&
            !gpuRequest && !latchRequest && !fenceFor && !fenceSince && !wbWaitFor && !wbWaitSince &&
            !padWbArmed && !padWbBusy && !padWbDeferredKick &&
            !pendingSwapRequest() && !padFamilyCurrent();
    }
    void pauseIdleVsync() {
        if (vsyncTimer && vsyncArmed && padIdleStandby()) {
            vsyncTimer->cancelTimeout();
            vsyncArmed = false;
        }
    }
    // Selector 72's registration of a vsync client ends in kickSwapQueue (slot 290), which arms the tick; the tick stops by itself once
    // the last client is removed.
    void armVsync() {
        padArmVblank();
        if(!vsyncTimer || vsyncArmed || !vsyncWanted() || padIdleStandby())return;
        vsyncArmed=true;vsyncNext=mach_absolute_time()+vsyncInterval;
        vsyncTimer->wakeAtTime(vsyncNext);native_legacy_vsync_observed(0,vsyncHz);
    }
    static void vsyncFired(OSObject *owner,IOTimerEventSource *) {static_cast<NativeLegacyDisplay *>(owner)->vsyncTick();}
    void vsyncTick() {
        vsyncArmed=false;
        if(!vsyncTimer)return;
        if(!vsyncWanted() || padIdleStandby()){native_legacy_vsync_observed(2,vsyncHz);return;}
        const uint64_t now=mach_absolute_time();
        const uint64_t effPeriod = caiPanelPeriod();
    if ((!padLastHwNotify || (now>=padLastHwNotify && now-padLastHwNotify>=2*effPeriod)) &&
        cai_timing::fresh(now,padLastNotify,effPeriod)) {
        cai_timing::note(cai_timing::Software);
        padLastNotify = now;
        native_legacy_vsync_notify(this,now,mach_continuous_time(),effPeriod);
        native_legacy_vsync_observed(1,padActivePanelHz ? padActivePanelHz : vsyncHz);
        ++opd2404_vblank_stats[5];
    }
        vsyncNext=cai_timing::watchdog(now,padLastHwNotify,vsyncNext,effPeriod);
        // Preserve the two-period deadline while hardware is driving clients.
        if (!padBlanked && !padChangingMode && (!padLastHwNotify ||
            (now>=padLastHwNotify && now-padLastHwNotify>=2*effPeriod))) {
            const auto next=caiPhase.tick(now,vsyncNext,effPeriod);
            if (next!=vsyncNext) cai_timing::note(cai_timing::PhaseAdjust);
            vsyncNext=next;
        }
        vsyncArmed=true;vsyncTimer->wakeAtTime(kIOTimeOptionsWithLeeway,vsyncNext,0);
    }
    void startVsync() {
        unsigned hz=native_legacy_refresh_hz();
        if(!hz || hz>240 || !primary || !bootMapping || vsyncTimer)return;
        IOWorkLoop *loop=getWorkLoop();
        if(!loop)return;
        IOTimerEventSource *timer=IOTimerEventSource::timerEventSource(this,&NativeLegacyDisplay::vsyncFired);
        if(!timer)return;
        if(loop->addEventSource(timer)!=kIOReturnSuccess){timer->release();return;}
        nanoseconds_to_absolutetime(1000000000ull/hz,&vsyncInterval);
        vsyncHz=hz;vsyncTimer=timer;native_legacy_vsync_observed(4,hz);
        // A client may already have registered: arm under the gate, like the registration does.
        loop->runAction([](OSObject *owner,void *,void *,void *,void *)->IOReturn {
            static_cast<NativeLegacyDisplay *>(owner)->armVsync();return kIOReturnSuccess;
        },this);
    }
    __attribute__((minsize)) void stopVsync() {
        if(!vsyncTimer)return;
        vsyncTimer->cancelTimeout();
        if(IOWorkLoop *loop=getWorkLoop())loop->removeEventSource(vsyncTimer);
        OSSafeReleaseNULL(vsyncTimer);vsyncArmed=false;
    }
public:
    IOReturn setProperties(OSObject *properties) override {
        IOReturn status=IOMobileFramebufferLegacy::setProperties(properties);
        if (!primary || (status!=kIOReturnSuccess && status!=kIOReturnUnsupported)) return status;
        auto *dict=OSDynamicCast(OSDictionary,properties);
        auto *level=dict ? OSDynamicCast(OSNumber,dict->getObject("IOMFBBrightnessLevel")) : nullptr;
        if (!level) return status;
        IOReturn applied=caiFramebufferBrightness(level);
        return dict->getCount()==1 && applied!=kIOReturnUnsupported ? applied : status;
    }
    // Called by the GPU client's completion (any thread): the swap is finished on the framebuffer's work loop.
    void gpuComplete(int status) {
        struct Args {NativeLegacyDisplay *display;int status;} args={this,status};
        IOWorkLoop *loop=getWorkLoop();
        auto action=[](OSObject *,void *a0,void *,void *,void *)->IOReturn {
            Args *a=static_cast<Args *>(a0);a->display->finishGpuSwap(a->status);return kIOReturnSuccess;
        };
        if(loop)loop->runAction(action,this,&args);else finishGpuSwap(status);
    }
    __attribute__((minsize)) void free() override {padStop();stopVsync();padFreePlans();if(logicalPM){PMstop();logicalPM=false;}primary=false;OSSafeReleaseNULL(bootMapping);IOMobileFramebufferLegacy::free();}
    __attribute__((minsize)) void stop(IOService *provider) override {
        padStop();
        stopVsync();
        transferred=false;gpuRequest=nullptr;gpuRetired=false;
        // The timer and cancellation must take ownership of a request on the same work loop.
        auto revoke=[](OSObject *owner,void *,void *,void *,void *)->IOReturn {
            auto *d=static_cast<NativeLegacyDisplay *>(owner);
            d->directToBoot();
            if(d->latchRequest && d->phase1){Phase1Write update;obsInc(4);}
            d->latchRequest=nullptr;d->pendingSlot=-1;
            return kIOReturnSuccess;
        };
        if(auto *loop=getWorkLoop())loop->runAction(revoke,this);
        else revoke(this,nullptr,nullptr,nullptr,nullptr);
        if(fenceTimer){fenceTimer->cancelTimeout();if(IOWorkLoop *loop=getWorkLoop())loop->removeEventSource(fenceTimer);OSSafeReleaseNULL(fenceTimer);}
        if(latchTimer){latchTimer->cancelTimeout();if(IOWorkLoop *loop=getWorkLoop())loop->removeEventSource(latchTimer);OSSafeReleaseNULL(latchTimer);}
        directOn=false;
        setLegacyPmEnabled(false);
        if(logicalPM){PMstop();logicalPM=false;}
        primary=false;IOMobileFramebufferLegacy::stop(provider);OSSafeReleaseNULL(bootMapping);
    }
    // The panel is already lit by the firmware's GOP framebuffer, which is the one thing the original code's power-state word (the "powered" word
    // of the state pair) is meant to say; the platform subclass that normally writes it is not part of this
    // port, so without it the user client's wait (selector 6) answers kIOReturnBusy forever and the compositor never presents. This is the
    // original state setter (the virtual the original code calls with this same request shape) with only the powered word named.
    static constexpr uintptr_t kLegacyPmEnabledOffset = 0x8c;
    static constexpr uintptr_t kLegacyActualCtrlPowerOffset = 0x1c14;
    static constexpr uintptr_t kLegacyActualPanelPowerOffset = 0x1c18;
    void setLegacyPmEnabled(bool enabled) {
        *(reinterpret_cast<uint8_t *>(this) + kLegacyPmEnabledOffset) = enabled ? 1u : 0u;
    }
    void setLegacyActualPowerState(uint32_t on) {
        *reinterpret_cast<uint32_t *>(reinterpret_cast<uint8_t *>(this) + kLegacyActualCtrlPowerOffset) = on;
        *reinterpret_cast<uint32_t *>(reinterpret_cast<uint8_t *>(this) + kLegacyActualPanelPowerOffset) = on;
    }
    void announcePoweredByFirmware() {
        OriginalLegacyStateRequest request={1,0,0,1,1,{}};
        applyStateRequest(&request,false);
        setLegacyActualPowerState(1u);
    }
    __attribute__((minsize)) bool start(IOService *provider) override {
        unsigned observe=0;
        phase1=PE_parse_boot_argn("phase1-obs",&observe,sizeof observe) && observe==1;
        if(!startDisplay(provider))return false;
        if(phase1) {
            if(!gPhase1LatchLock) gPhase1LatchLock = IOLockAlloc();
            if(!gPhase1LatchRing) gPhase1LatchRing = static_cast<Phase1DisplayLatchRecord *>(IOMallocData(kPhase1LatchRingCap * sizeof(Phase1DisplayLatchRecord)));
            if(gPhase1LatchRing) memset(gPhase1LatchRing, 0, kPhase1LatchRingCap * sizeof(Phase1DisplayLatchRecord));
            gPhase1LatchWritten = 0;
            obsSet(0,3);
        }
        publishOneLayer();
        startVsync();startDirect();return true;
    }
    // CoreAnimation reads how many layers the display scans out from IOMFBNumLayers (MaxNumLayers). Without the property it may hand a
    // full-screen layer (an app's Metal layer) to the display as a detached layer of its own, copied through the IOSurfaceAccelerator
    // scaler, which does not exist here (backboardd aborts: "Failed to create IOSurfaceAccelerator"). This display scans out one layer.
    void publishOneLayer() {
        const bool detach = padDetachEnabled();
        OSDictionary *layers=OSDictionary::withCapacity(1);
        OSNumber *count=OSNumber::withNumber(detach ? kPadLayers : 1ULL,32);
        if(layers && count && layers->setObject("MaxNumLayers",count))setProperty("IOMFBNumLayers",layers);
        if(detach) {
            setProperty("IOMFBDisableFlip", kOSBooleanTrue);
            setProperty("IOMFBYUVSupportKey", kOSBooleanFalse);
            setProperty("IOMFBYUV420UnSupported", kOSBooleanTrue);
            setProperty("IOMFBYUVPackedUnSupported", kOSBooleanTrue);
        }
#if defined(NATIVE_LEGACY_MACOS) && NATIVE_LEGACY_MACOS
        setProperty("SupportRelbufInfoCb", 1ULL, 32);
#endif
        OSSafeReleaseNULL(count);OSSafeReleaseNULL(layers);
    }
    bool startDisplay(IOService *provider) {
        if(!padPreparePlans()) return false;
        caiReadSwapOptions();
        const bool probes = padSwapHistoryRequested();
        __atomic_store_n(&padSwapProbes, probes, __ATOMIC_RELAXED);
        if(!IOMobileFramebufferLegacy::start(provider))return false;
        if (!native_legacy_ring && probes) {
            const uint32_t cap=65536;
            volatile uint64_t (*memory)[2]=(volatile uint64_t (*)[2])IOMallocZero(sizeof(uint64_t)*2*cap);
            if(memory) {native_legacy_ring=memory;native_legacy_ring_cap=cap;}
        }
        if(primary && bootMapping)announcePoweredByFirmware();
        unsigned enabled=0;PE_parse_boot_argn("offline-legacy-pm",&enabled,sizeof(enabled));
        if(!enabled)return true;
        unsigned phase=0;PE_parse_boot_argn("offline-legacy-phase",&phase,sizeof(phase));
        if(enabled!=1 || phase!=4 || !provider || !bootMapping || !primary) {
            native_legacy_pm_observed(1,kIOReturnNotReady,0);IOMobileFramebufferLegacy::stop(provider);return false;
        }
        // Actual IOKit PM lifecycle for logical scanout scheduling only. GOP
        // provides no panel power switch: neither state advertises physical
        // power output, power control or a hardware power transition.
        static IOPMPowerState states[2]={};
        states[0].version=states[1].version=1;
        states[1].capabilityFlags=kIOPMDeviceUsable;
        PMinit();logicalPM=initialized;
        if(!logicalPM){native_legacy_pm_observed(1,kIOReturnNotReady,0);IOMobileFramebufferLegacy::stop(provider);return false;}
        provider->joinPMtree(this);
        IOReturn status=registerPowerDriver(this,states,2);native_legacy_pm_observed(1,status,0);
        if(status==kIOReturnSuccess){status=changePowerStateToPriv(1);native_legacy_pm_observed(2,status,1);}
        if(status!=kIOReturnSuccess){setLegacyPmEnabled(false);PMstop();logicalPM=false;IOMobileFramebufferLegacy::stop(provider);return false;}
        setLegacyActualPowerState(1u);
        setLegacyPmEnabled(true);
        return true;
    }
// SPDX-License-Identifier: BSD-2-Clause-Patent
    static __attribute__((minsize)) int padApiPowerTrampoline(void *owner, unsigned long ordinal)
    {
        return static_cast<int>(static_cast<NativeLegacyDisplay *>(owner)->setAPIPowerState(ordinal, nullptr));
    }

    IOReturn setAPIPowerState(unsigned long ordinal, IOService *) override
    {
        opd2404_register_gop_power_fn(&NativeLegacyDisplay::padApiPowerTrampoline);
        opd2404_note_gop_power_request(ordinal);
        if (ordinal > 1 || !logicalPM || !primary || !bootMapping)
            return kIOReturnUnsupported;
#ifndef OPD2404_DIRECT_GOP
        if (!ordinal) return kIOReturnUnsupported;
#endif
        auto *loop = getWorkLoop();
        if (!loop)
            return kIOReturnNotReady;
        return loop->runAction([](OSObject *owner, void *argument, void *, void *, void *) -> IOReturn {
            auto *display = static_cast<NativeLegacyDisplay *>(owner);
            const uint32_t on = argument != nullptr;
#ifdef OPD2404_DIRECT_GOP
            const bool wasBlanked = display->padBlanked;
            if (!on) {
                // Mark touch/display asleep and shut LEDs off BEFORE blanking DPU
                // so the user never sees a 50 ms gray-black clear flash and TouchProbe
                // pauses SPI before any sleep/wake GPIO 133 reset race.
                caiSetDisplayAsleep(true);
#if PAD_BACKLIGHT_PM
                (void)opd2404_backlight_power(false);
#endif
                if (!display->padBlankForSleep()) {
#if PAD_BACKLIGHT_PM
                    if (!wasBlanked) (void)opd2404_backlight_power_restore(true);
#endif
                    caiSetDisplayAsleep(wasBlanked);
                    native_legacy_pm_observed(5, kIOReturnNotReady, on);
                    return kIOReturnNotReady;
                }
            }
#endif
            // Only mark controller/panel power ON when waking; forcing them ON
            // during ordinal==0 breaks macOS display sleep state transitions.

            OriginalLegacyStateRequest state{0, on, 0, on, 1, {}};
            const IOReturn status = display->applyStateRequest(&state, false);
#ifdef OPD2404_DIRECT_GOP
            if (status == kIOReturnSuccess) {
#if PAD_BACKLIGHT_PM
                // The glass must leave DCS sleep before either LED string
                // comes on. On sleep, LEDs are already dark above; enter DCS sleep.
                if ((on && (!display->padPanelStandby(false) || !opd2404_backlight_power(true))) ||
                    (!on && !display->padPanelStandby(true))) {
                    // Undo both the family power state and physical
                    // transition on failure. Preserve the last successful
                    // sleep state for the next request.
                    if (wasBlanked) {
                        (void)opd2404_backlight_power(false);
                        (void)display->padPanelStandby(true);
                    } else if (display->padPanelStandby(false)) {
                        (void)opd2404_backlight_power_restore(true);
                    }
                    const uint32_t prior = wasBlanked ? 0u : 1u;
                    OriginalLegacyStateRequest rollback{0,prior,0,prior,1,{}};
                    (void)display->applyStateRequest(&rollback,false);
                    display->setLegacyActualPowerState(prior);
                    display->padBlanked = wasBlanked;
                    if (!wasBlanked) opd2404_gop_bump_wake_gen();
                    caiSetDisplayAsleep(wasBlanked);
                    display->armVsync();
                    native_legacy_pm_observed(5, kIOReturnNotReady, on);
                    return kIOReturnNotReady;
                }
#endif
                display->setLegacyActualPowerState(on);
                display->padBlanked = !on;
                if (on) opd2404_gop_bump_wake_gen();
                caiSetDisplayAsleep(!on);
                display->padArmVblank();
                if (on) display->kickSwapQueue();
                else display->pauseIdleVsync();
            } else {
                display->padBlanked = wasBlanked;
                if (!on && !wasBlanked) {
#if PAD_BACKLIGHT_PM
                    (void)opd2404_backlight_power_restore(true);
#endif
                    caiSetDisplayAsleep(false);
                    display->armVsync();
                }
            }
#endif
            IOLog("cai-pm: api-power on=%u status=0x%x blanked=%u\n", on, (unsigned)status, (unsigned)display->padBlanked);
            native_legacy_pm_observed(5, status, on);
            return status;
        }, this, reinterpret_cast<void *>(ordinal));
    }

    IOReturn setPowerState(unsigned long ordinal,IOService *device) override {
        opd2404_register_gop_power_fn(&NativeLegacyDisplay::padApiPowerTrampoline);
        if(!logicalPM)return IOMobileFramebufferLegacy::setPowerState(ordinal,device);
        if(ordinal>1 || !bootMapping){native_legacy_pm_observed(3,kIOReturnUnsupported,ordinal);return kIOReturnUnsupported;}
        native_legacy_pm_observed(3,kIOReturnSuccess,ordinal);
        IOReturn status=IOMobileFramebufferLegacy::setPowerState(ordinal,device);
        native_legacy_pm_observed(4,status,ordinal);return status;
    }
    // The explicit offline system-client experiment publishes only the real
    // GOP mode. Unknown backend calls retain their stop-with-caller guards.
    void registerService(IOOptionBits options=0) override {
        unsigned enabled=0;PE_parse_boot_argn("offline-legacy-register",&enabled,sizeof(enabled));
        if(enabled!=1)native_legacy_backend_guard(84,this,__builtin_return_address(0));
        // Nothing in the family publishes IOMFBDisplayRefresh (its platform subclass does), and without it the render server keeps its own
        // 1/60 s heartbeat (int-210: refresh=0). Publish it before any client can find the display, only when vsync asks for more.
        unsigned hz=native_legacy_refresh_hz();
        if(primary) PE_parse_boot_argn("cai-t",&caiLayout.enabled,sizeof(caiLayout.enabled));
        if(primary && hz>=60 && hz<=240) {
            const bool published=native_legacy_set_refresh_properties(this);
            UNIXNU_FIX_LOG("Stage-2","Display","register hz=%u published=%u relbuf=0",
                hz,unsigned(published));
        }
#if defined(NATIVE_LEGACY_MACOS) && NATIVE_LEGACY_MACOS
        setProperty("SupportRelbufInfoCb", 1ULL, 32);
#endif
        IOService::registerService(options);native_legacy_registration_observed(this);
    }
    bool isMainDisplay() override {return primary;}
    // The render server paces its display timer by the minimum refresh interval in IOMFBDisplayRefresh (int-209: no vsync client ever
    // registered, frames came every 16.7 ms), and the generic slot 301 fixes it at 1/60 s. With vsync=<Hz> it reports the panel's
    // own rate instead; the maximum interval and the step keep the original values. Words in 32.32 seconds, then their mach times.
    // The original maximum interval is 1/24 s (int-240), which offers the render server a 24 to vsync Hz range. The panel has no
    // variable refresh, so vsync-fixed=1 reports the maximum interval equal to the minimum: one fixed rate.
    bool getRefreshAttributes(uint64_t *words,bool fixed) override {
        if(!IOMobileFramebufferLegacy::getRefreshAttributes(words,fixed) || !words)return false;
        unsigned hz=native_legacy_refresh_hz();
        if(!hz || hz>240)return true;
        unsigned locked=0;PE_parse_boot_argn("vsync-fixed",&locked,sizeof(locked));
        const uint64_t interval=(1ull<<32)/hz;
        uint64_t machTime=0;nanoseconds_to_absolutetime(interval*1000000000ull>>32,&machTime);
        words[0]=interval;words[1]=machTime;
        // Each transport mode runs at a discrete rate. Keep the old =2 alias.
        if(fixed || locked==1 || locked==2){words[2]=interval;words[3]=machTime;}
        native_legacy_vsync_observed(5,hz);
        return true;
    }
    // A swap the client submitted while the previous one was still on its way (transferred) is not kicked by the family again: without the
    // re-kick after each retirement it waited for the next submission (int-143: every offer came one frame late, a still screen showed the
    // previous frame until the user touched it again). A retirement inside a kick only asks the running kick to loop.
    bool kicking=false,rekick=false;
    void kickSwapQueue() override {
        armVsync();
        if(kicking){rekick=true;return;}
        kicking=true;
        do {
            rekick=false;
            kickOnce();
            gpuBypass=false;
        } while(rekick && !transferred);
        kicking=false;
    }
// Read the extra CPU barrier before the ordinary GPU-fence check. Returning
// ready here never bypasses padQuerySwapFences or the dual-interface latch.
unsigned caiPanelState(OSObject *surface) {
    if(!surface) return 0;
    const uint32_t fmt=native_legacy_surface_format(surface);
    const uint64_t stride=padSurfaceStride(surface);
    if(!cai_panel::isPanelFormat(fmt,stride) || native_legacy_surface_width(surface)!=3000u ||
       native_legacy_surface_height(surface)!=2120u) return 0;
    const uint64_t span=cai_panel::spanFor(stride);
    const auto size=native_legacy_surface_allocation(surface);
    if(!span || (size!=span && size!=((span+16383ULL)&~16383ULL))) return 0;
    auto *md=native_legacy_surface_descriptor(surface);
    if(!md || !md->metaCast("IOMemoryDescriptor") || md->getLength()<span) return 2;
    auto *view=padMapSource(md,true);
    const auto addr=view && view->getLength()>=span?view->getVirtualAddress():0;
    auto *tag=cai_panel::word(reinterpret_cast<void*>(addr),span,stride);
    const unsigned state=tag?cai_panel::gate(tag):2u;
    OSSafeReleaseNULL(view);
    return state;
}
bool caiWaitWrite(const OriginalLegacySwapRequest *request, unsigned state) {
    if(!state) {
        if(wbWaitFor==request){wbWaitFor=nullptr;wbWaitSince=0;}
        return false;
    }
    const auto now=mach_absolute_time();
    if(wbWaitFor!=request) {
        wbWaitFor=request;
        wbWaitSince=now;
    } else if(!wbWaitSince) {
        wbWaitSince=now;
    }
    uint64_t ns=0;
    absolutetime_to_nanoseconds(now-wbWaitSince,&ns);
    if(state==1 && ns<250000000ULL && fenceTimer) {
        transferred=true;
        fenceTimer->setTimeoutUS(ns<18000000ULL?180:1000);
    } else {
        IOLog("cai-wb: drop=%u us=%llu\n",state,(unsigned long long)ns/1000);
        wbWaitFor=nullptr;wbWaitSince=0;
        padForgetSwapFence(request);
        finishTransfer(request,true);
    }
    return true;
}
bool caiWaitLayers(const OriginalLegacySwapRequest *request, const PadSwapPlan &plan) {
    // A ready layer must not reset another layer's wait origin. Keep the
    // original first-blocker ordering and check the request deadline once.
    unsigned state=0;
    for (const auto &layer : plan.layers) {
        if (!layer.active || !layer.updated) continue;
        state=caiPanelState(layer.surface);
        if (state) break;
    }
    return caiWaitWrite(request,state);
}
    void kickOnce() {
        stat(1);
        if(!caiTransferEnabled || !logicalPM || !bootMapping || !primary){stat(3);return;}
        if(transferred && !padPending && !gpuRequest && !latchRequest && !fenceSince && !wbWaitSince) {
        ++padDpuDiag.staleTransRescued;
        transferred = false;
    }
    if(transferred || padPending){stat(2);padUpdateLiveDiag(padPending ? 3u : 2u);return;}
        const OriginalLegacySwapRequest *request=pendingSwapRequest();
        if(!request){stat(4);padUpdateLiveDiag(4u);return;}
    if(!isValidated(request) && !padAdoptUnvalidatedSwap(request)){
        stat(4); padUpdateLiveDiag(5u);
        finishTransfer(request, true);
        return;
    }
    // A timer retry owns the same validated queue head and captured fence.
    // Wait before fetching surface geometry or acquiring scanout again.
    const bool retryFence = padReady && fenceFor == request && fenceSince;
    if (padWbArmed) { padWbDeferredKick = true; padUpdateLiveDiag(6u); return; }
    if (retryFence && !gpuWrote(request)) { transferred=true; padUpdateLiveDiag(7u); return; }


        // This bounded first-frame transfer preserves the original queue's
        // resource ownership. Separately gated retirement follows the copy;
        // neither path signals a hardware fence, announces a vblank or
        // claims general producer synchronization.
        // The owned GPU instrument completes its work before submission.
        // The separate original software-renderer experiment uses completed
        // synchronous CPU surfaces, with no GPU or display fence fabricated.
        OSObject *surface=nullptr;
        PadSwapPlan storedPlan{};
        if(padCopyValidatedPlan(request, &storedPlan)) {
            const PadSwapPlan execPlan = padResolvePlanForKick(storedPlan);
            if(!execPlan.blank && !execPlan.singleFull) {
                if(!retryFence && padInitialize() && !gpuWrote(request)) { transferred=true; padUpdateLiveDiag(8u); return; }
                if (caiWaitLayers(request,execPlan)) return;
                padTryMultiLayerSwap(request, execPlan);
                padUpdateLiveDiag(9u);
                return;
            }
            surface = execPlan.blank ? nullptr : execPlan.layers[0].surface;
        } else {
            __atomic_fetch_add(&opd2404_dpu_detach_stats[46],1u,__ATOMIC_RELAXED);
            uint32_t u=0; memcpy(&u,reinterpret_cast<const unsigned char *>(request)+kRequestMasks,4);
            opd2404_dpu_detach_stats[47]=u;
            memcpy(&surface,reinterpret_cast<const unsigned char *>(request)+kRequestSurfaces,sizeof(surface));
        }
        if(!surface) {
            // Validated blank swap (all layers disabled over black): solid-fill the actual GOP.
            PE_Video blank={};
            uint32_t bw=0,bh=0;getDisplayDimensions(&bw,&bh);
            uint64_t blankLength=(uint64_t)bw*bh*4;
            if(PE_current_console(&blank) || blank.v_baseAddr!=bootMapping->getPhysicalAddress() ||
               blank.v_width!=bw || blank.v_height!=bh || blank.v_depth!=32 || blank.v_rotate ||
               !native_legacy_surface_bounds(bw,bh,blank.v_rowBytes,bootMapping->getLength(),bootMapping->getLength())) {
                native_legacy_transfer_observed(kIOReturnNotReady,request,0);return;
            }
            if(!native_legacy_prepare_scanout()) {native_legacy_transfer_observed(kIOReturnNotReady,request,0);return;}
            if (padInitialize()) {
            padDraw(nullptr, 0, 0, false);
            native_legacy_frame_observed(1,0,0,0,0,0);
            stat(8); note(8,-1,request);
            padSubmit(request);
            return;
        }
            directToBoot();
            if(!native_legacy_fill_pixels(reinterpret_cast<volatile void *>(bootMapping->getVirtualAddress()),
                bootMapping->getLength(),blank.v_rowBytes,bw,bh,0xff000000U)) {
                native_legacy_transfer_observed(kIOReturnBadArgument,request,0);return;
            }
            __asm__ volatile("dsb sy" ::: "memory");
            shadowValid=false;
            transferred=true;
            native_legacy_frame_observed(1,0,0,0,0,0);
            stat(8);note(8,-1,request);
            {const uint32_t colors[4]={0xff000000U,0,0,0};const uint64_t counts[4]={(uint64_t)bw*bh,0,0,0};native_legacy_frame_colors_observed(colors,counts,0);}
            native_legacy_transfer_observed(kIOReturnSuccess,request,blankLength);
            finishTransfer(request);
            return;
        }
        if(!surface->metaCast("IOSurface"))return;
        IOMemoryDescriptor *memory=native_legacy_surface_descriptor(surface);
        PE_Video video={};
        uint32_t width=0,height=0;getDisplayDimensions(&width,&height);
        uint64_t length=(uint64_t)width*height*4;
        uint64_t sourceStride=padSurfaceStride(surface);
        uint64_t allocation=native_legacy_surface_allocation(surface);
        if(!memory || !memory->metaCast("IOMemoryDescriptor") || !(native_legacy_surface_bounds(width,height,sourceStride,allocation,memory->getLength()) && caiHalfFits(native_legacy_surface_format(surface), width,height,sourceStride,allocation,memory->getLength())) ||
           native_legacy_surface_width(surface)<width || native_legacy_surface_height(surface)<height ||
           !nativeScanoutFormat(native_legacy_surface_format(surface),native_legacy_surface_planes(surface)) ||
           PE_current_console(&video) || video.v_baseAddr!=bootMapping->getPhysicalAddress() ||
           video.v_width!=width || video.v_height!=height || video.v_depth!=32 || video.v_rotate ||
           !native_legacy_surface_bounds(width,height,video.v_rowBytes,bootMapping->getLength(),bootMapping->getLength())) {
            native_legacy_transfer_observed(kIOReturnNotReady,request,0);return;
        }
        // The diagnostic renderer repaints the page over the scanout until it is told the system owns the display; the GPU path needs that as much
        // as the CPU copy (int-093: accepted swaps were GPU-copied under a page that kept drawing).
        if (!retryFence && padInitialize() && !gpuWrote(request)) { transferred = true; padUpdateLiveDiag(12u); return; }
        if (caiWaitWrite(request, caiPanelState(surface))) return;
        if(!gpuBypass) {
            if(!native_legacy_prepare_scanout()) {native_legacy_transfer_observed(kIOReturnNotReady,request,0);return;}
        }
        noteSurface(surface,memory);
        const uint32_t format=native_legacy_surface_format(surface),planes=native_legacy_surface_planes(surface);
        const bool half=nativeHalf(format,planes);
        if(half && padSwapProbesEnabled()) {
            // Every 32nd half-float frame: the centre pixel's four raw components and the sample count, for the boot log. They tell
            // whether a compositor writes linear or encoded values (a mid grey is 0.214 linear and 0.5 encoded).
            static uint32_t tick;
            if((tick++&31)==0) {
                uint16_t pixel[4]={};
                IOMemoryDescriptor *descriptor=OSDynamicCast(IOMemoryDescriptor,memory);
                const uint64_t offset=(uint64_t)(height/2)*sourceStride+(uint64_t)(width/2)*8;
                if(descriptor && offset+8<=descriptor->getLength() && descriptor->readBytes(offset,pixel,8)==8) {
                    native_legacy_center_half[0]=(uint64_t)pixel[0]|(uint64_t)pixel[1]<<16|(uint64_t)pixel[2]<<32|(uint64_t)pixel[3]<<48;
                    native_legacy_center_half[1]=native_legacy_center_half[1]+1;
                }
            }
        }
        if(directOn && !half && !gpuBypass && latchRequest)stat(5);
        if(phase1) {
            Phase1Write update;
            if(obsGet(5)!=sourceStride) {
                if(obsGet(5))obsInc(9);
                obsSet(5,sourceStride);
            }
            obsSet(6,format);obsSet(7,planes);
        }
        if(directOn && !half && !gpuBypass && !latchRequest) {
            if(!gpuWrote(request)) {transferred=true;return;}
            const int slot=directSlot(surface,memory);
            if(slot>=0) {
                if(phase1) {
                    bool obs5Valid=false, readErr=false;
                    sampleSurfaceDigest(directSlots[slot].memory, sourceStride, width, height,
                                        &pendingContentHash, &pendingObs5FrameId, &obs5Valid, &readErr);
                    pendingDigestFlags = (uint8_t)((readErr ? (1u << 4) : 0u) | (obs5Valid ? (1u << 5) : 0u));
                    pendingFlipSubmitUs = nowUs();
                    pendingFenceWaitUs = lastFenceWaitUs;
                }
                native_legacy_swap_stage(1);
                flip(directSlots[slot].iova,uint32_t(sourceStride));directBoot=false;
                native_legacy_direct[0]=native_legacy_direct[0]+1;countFormat(5);
                if(phase1) {
                    Phase1Write update;
                    obsInc(1);obsSet(8,1);obsInc(26);obsValidatedUs=padValidatedTime(request);
                }
                stat(9);note(4,slot,request);noteFlipDelay(request);
                shadowValid=false;pendingSlot=slot;latchRequest=request;transferred=true;
                latchStart=mach_absolute_time();latchTimer->setTimeoutUS(500);
                return;
            }
            native_legacy_direct[7]=native_legacy_direct[7]+1;
        }
        directToBoot();
        stat(7);note(7,-1,request);
        if(!gpuBypass && native_legacy_gpu_offer(this,memory,sourceStride,width,height,half?halfOfferFormat():NGP_BGRX8888)) {
            // The GPU writes the scanout memory behind the CPU's back: the differential copy's picture of it is stale from now on.
            native_legacy_swap_stage(1);countFormat(half?7:6);
            obsPath(half?3:2);
            shadowValid=false;gpuRequest=request;gpuTraceRequest=traceId(request);gpuLength=length;transferred=true;
            // The compositor renders the next frame only after this swap retires, so retiring at the end of the copy serialized render and
            // copy (int-243: about 4.4 ms render then about 3 ms copy per frame). Retire now: the presenter holds its own reference to this
            // frame's memory, the previous frame's copy has finished (transferred held this one back), and the next swap still waits for
            // the copy because transferred stays set until finishGpuSwap.
            unsigned early=1;PE_parse_boot_argn("early-retire",&early,sizeof(early));
            if(early==1 && retireSwap(request,true)) {
                gpuRetired=true;native_legacy_early_retires=native_legacy_early_retires+1;
            }
            return;
        }
        // Surfaces may be write-combined (iPadOS 27 display surfaces are): reading them uncached costs seconds per frame. Read through
        // a cacheable view, after cleaning and invalidating it so lines from the previous frame are not reused.
        const bool dpuReady = padInitialize();
        const bool directCandidate = dpuReady && padUseSlots &&
            nativeDirectRgb(native_legacy_surface_format(surface), native_legacy_surface_planes(surface)) &&
            !padBlanked && sourceStride <= 0xffff && !(sourceStride & 3) &&
            sourceStride * height <= UINT32_MAX;
        opd2404_dpu_detach_stats[51] = (dpuReady?1u:0u) | (padUseSlots?2u:0u) | (directCandidate?4u:0u) | ((&native_ufs_dpu_state ? native_ufs_dpu_state : 0u) & 0xffff0000u) | ((uint32_t)(&native_ufs_dpu_state ? (native_ufs_dpu_state & 0xffu) : 0u) << 8);
        const uint64_t mappingStart = nowUs();
        IOMemoryMap *source=padMapSource(memory, directCandidate);
        if(!source || !source->getVirtualAddress() || source->getLength()<allocation) {
            OSSafeReleaseNULL(source);native_legacy_transfer_observed(kIOReturnNoMemory,request,0);return;
        }
        opd2404_source_views[2] = static_cast<uint32_t>(nowUs() - mappingStart);
        if (directCandidate) {
        const int slot = directSlot(surface, memory);
        if (slot == -2 || (slot >= 0 && padSlotUbwc[slot].active &&
            !padQuerySlotUbwc(slot, uint32_t(sourceStride), padFullGeom).active)) {
            OSSafeReleaseNULL(source);
            padDpuCount(padDpuPerf.rejects);
            native_legacy_transfer_observed(kIOReturnBadArgument, request, 0);
            finishTransfer(request, true);
            return;
        }
        if (slot >= 0) {
            const uint64_t began = nowUs();
            if (!padSlotCompMem[slot]) {
                padCleanDirectScanout(request, slot, directSlots[slot].physical, source->getVirtualAddress(),
                                      static_cast<unsigned>(sourceStride * height), source->getLength());
            }
            opd2404_source_views[3] = static_cast<uint32_t>(nowUs() - began);
            OSSafeReleaseNULL(padNextView);
            padNextView = source;
            countFormat(5);
            const uint32_t sFmt = native_legacy_surface_format(surface);
            caiImported(sFmt,sourceStride);
            padSubmit(request, slot, uint32_t(sourceStride), sFmt, padReadTransfer(surface, sFmt));
            return;
        }
        OSSafeReleaseNULL(source);
        source = padMapSource(memory, false);
        if (!source || !source->getVirtualAddress() || source->getLength() < allocation) {
            OSSafeReleaseNULL(source);native_legacy_transfer_observed(kIOReturnNoMemory,request,0);return;
        }
    }
    const uint64_t cpuFlushStart = nowUs();
    flush_dcache64((addr64_t)source->getVirtualAddress(), (unsigned)source->getLength(), false);
    opd2404_source_views[3] = static_cast<uint32_t>(nowUs() - cpuFlushStart);
    if (dpuReady) {
        uint64_t begin, end;
        __asm__ volatile("isb\n\tmrs %0, cntpct_el0" : "=r"(begin) :: "memory");
        const bool copied = padDraw(reinterpret_cast<const uint8_t *>(source->getVirtualAddress()),
                                    sourceStride, source->getLength(), half);
        __asm__ volatile("dsb sy\n\tisb\n\tmrs %0, cntpct_el0" : "=r"(end) :: "memory");
        OSSafeReleaseNULL(source);
        if (!copied) { native_legacy_transfer_observed(kIOReturnBadArgument,request,0); return; }
        native_legacy_copy_timing_observed(end-begin, padTailShown ? length : 3ull*padWidth*padHeight);
        countFormat(half ? 9 : 8);
        padSubmit(request);
        return;
    }
        if(half) {
            if(!native_legacy_prepare_scanout()) {OSSafeReleaseNULL(source);native_legacy_transfer_observed(kIOReturnNotReady,request,0);return;}
            uint64_t copyStart;__asm__ volatile("isb\n\tmrs %0, cntpct_el0":"=r"(copyStart));
            if(!convertHalfRows(reinterpret_cast<volatile void *>(bootMapping->getVirtualAddress()),bootMapping->getLength(),video.v_rowBytes,
                reinterpret_cast<const void *>(source->getVirtualAddress()),source->getLength(),sourceStride,width,height)) {
                OSSafeReleaseNULL(source);native_legacy_transfer_observed(kIOReturnBadArgument,request,0);return;
            }
            __asm__ volatile("dsb sy" ::: "memory");
            {uint64_t copyEnd;__asm__ volatile("isb\n\tmrs %0, cntpct_el0":"=r"(copyEnd));native_legacy_copy_timing_observed(copyEnd-copyStart,length);}
            shadowValid=false;OSSafeReleaseNULL(source);transferred=true;countFormat(9);
            obsPath(5);
            native_legacy_transfer_observed(kIOReturnSuccess,request,length);
            finishTransfer(request);
            return;
        }
        if(!native_legacy_copy_layout(reinterpret_cast<volatile void *>(bootMapping->getVirtualAddress()),
            bootMapping->getLength(),video.v_rowBytes,reinterpret_cast<const void *>(source->getVirtualAddress()),
            source->getLength(),sourceStride,width,height)) {
            OSSafeReleaseNULL(source);native_legacy_transfer_observed(kIOReturnBadArgument,request,0);return;
        }
        if(!native_legacy_prepare_scanout()) {
            OSSafeReleaseNULL(source);native_legacy_transfer_observed(kIOReturnNotReady,request,0);return;
        }
        uint64_t copyStart;__asm__ volatile("isb\n\tmrs %0, cntpct_el0":"=r"(copyStart));
        uint64_t stored=UINT64_MAX;
        {
            // Store only what changed since the previous frame (the scanout memory is slow device memory).
            uint64_t need=(uint64_t)width*height*4;
            // Differential copy is opt-in (fb-diff=1): on hardware it reads the whole source every frame and was not faster
            // than the plain copy (143-285 ms per swap either way), and the first boots with it were followed by an unresponsive
            // lock screen that disappeared with the plain copy (int-005).
            static int diffOff=-1;
            if(diffOff<0){unsigned v=0;PE_parse_boot_argn("fb-diff",&v,sizeof v);diffOff=(v!=1);}
            if(!diffOff && !shadow && need<=(64ull<<20)){shadow=IOMallocAligned((vm_size_t)need,16384);if(shadow){shadowBytes=need;shadowValid=false;}}
            if(!diffOff && shadow && shadowBytes>=need)
                stored=native_legacy_copy_diff(reinterpret_cast<volatile void *>(bootMapping->getVirtualAddress()),
                    bootMapping->getLength(),video.v_rowBytes,reinterpret_cast<const void *>(source->getVirtualAddress()),
                    source->getLength(),sourceStride,width,height,shadow,shadowValid);
            if(stored!=UINT64_MAX)shadowValid=true;
        }
        if(stored==UINT64_MAX) {
            shadowValid=false;
            if(!native_legacy_copy_pixels(reinterpret_cast<volatile void *>(bootMapping->getVirtualAddress()),
                bootMapping->getLength(),video.v_rowBytes,reinterpret_cast<const void *>(source->getVirtualAddress()),
                source->getLength(),sourceStride,width,height)) {
                OSSafeReleaseNULL(source);native_legacy_transfer_observed(kIOReturnBadArgument,request,0);return;
            }
            stored=length;
        }
        __asm__ volatile("dsb sy" ::: "memory");
        {uint64_t copyEnd;__asm__ volatile("isb\n\tmrs %0, cntpct_el0":"=r"(copyEnd));native_legacy_copy_timing_observed(copyEnd-copyStart,stored);}
        OSSafeReleaseNULL(source);transferred=true;countFormat(8);obsPath(4);
        native_legacy_transfer_observed(kIOReturnSuccess,request,length);
        finishTransfer(request);
    }
    // The GPU client reported its copy (status 0) or lost it. Success retires the swap like a finished copy; anything else uses the CPU copy.
    void finishGpuSwap(int status) {
        const OriginalLegacySwapRequest *request=gpuRequest;
        if(!request)return;
        gpuRequest=nullptr;
        if(gpuRetired) {
            // The swap retired when the client took it; its copy ending only releases the next frame. A failed copy loses this frame
            // (the next one takes the CPU copy).
            gpuRetired=false;
            if(status==0)native_legacy_transfer_observed(kIOReturnSuccess,request,gpuLength);
            else {native_legacy_early_failures=native_legacy_early_failures+1;native_legacy_gpu_fallback_observed(status);gpuBypass=true;}
            transferred=false;kickSwapQueue();return;
        }
        if(status==0) {
            native_legacy_transfer_observed(kIOReturnSuccess,request,gpuLength);
            finishTransfer(request,true);return;
        }
        native_legacy_gpu_fallback_observed(status);
        transferred=false;gpuBypass=true;kickSwapQueue();
    }
    // Hands the pending head to the unchanged family's completion. Leaves transferred alone: the callers decide when the next frame may go.
    bool retireSwap(const OriginalLegacySwapRequest *request,bool force) {
        if(!caiRetireEnabled && !force)return false;
        if (padActiveRequest == request) {
        if (padFamilyCurrent() != request) return false;
        padActiveRequest = nullptr;
    } else if (!activateOnlyPendingSwap(request)) return false;
        stat(11);note(6,-1,request);
        removeValidated(request);
        IOMobileFramebufferLegacy::completeCurrentSwap();
        native_legacy_retirement_observed(this);
        return true;
    }
    // Separately gated retirement after a real scanout store, shared by copied and blank frames.
    void finishTransfer(const OriginalLegacySwapRequest *request,bool force=false,uint64_t edge=0,uint64_t cont=0) {
        // Only after the real copy and store barrier: select the actual pending head and let the unchanged family release it and wake
        // waiters. This reports memory scanout completion, not a panel vblank or hardware fence.
        if(!retireSwap(request,force)) {
        ++padDpuDiag.retireFailCount;
        padUpdateLiveDiag(16u);
        if (!padPending && !gpuRequest && !latchRequest && !fenceSince) {
            transferred = false;
            kickSwapQueue();
        }
        return;
    }
    if (edge && cont && padLastLatchAbs==edge && edge>padLastNotify) {
        caiSendVblank(edge,cont);
        if (padLastNotify==edge) cai_timing::note(cai_timing::Stamp);
    }
    if (validatedCount() > 8u) padPruneStaleValidated();
        // The unchanged family has retired this generation and released its current reference. Permit the next independently validated
        // single pending frame. Keep the latch set while completion can reenter this method, and whenever retirement remains disabled.
        transferred=false;
        kickSwapQueue();
    }
#if defined(NATIVE_LEGACY_CANCEL_SWAPS) && NATIVE_LEGACY_CANCEL_SWAPS
    bool cancelSwapsAfterTimeout() override {
        native_legacy_swap_timeouts=native_legacy_swap_timeouts+1;
        padRecordClearSnap();
        padCancelTimedPresent();
        padEndGpuWait();
        const unsigned cleared=padClearValidatedPlans();
        padSyncValidatedState();
        if (padPending) padCanceled = true;
        padActiveRequest = nullptr;
        __atomic_fetch_add(&opd2404_display_queue_events[1], 1u, __ATOMIC_RELAXED);
        __atomic_fetch_add(&opd2404_display_queue_events[2], cleared, __ATOMIC_RELAXED);
        if (fenceTimer) fenceTimer->cancelTimeout();
        fenceFor = nullptr;
        fenceTarget = 0;
        fenceSince = 0;
        fenceCaptured = fenceSlow = traceGpuComplete = false;
        gpuRequest = nullptr;
        gpuRetired = transferred = false;
        // The family owns the queue references and the notifications to its clients.
        return true; // 24A446 cancels the family queue after the hook.
    }
#endif
#if defined(NATIVE_LEGACY_MACOS) && NATIVE_LEGACY_MACOS
    // macOS: the family calls this slot (notify_swap_done_gated) as the current swap completes. Its swap info goes to the clients
    // that asked for it (swap_info_notify_dispatch_gated, which calls doSwapInfoNotify per request) unless notifications are held,
    // then the held ones go first. Layout and words as the virtual-machine display fills them: swap ID, then the family's swap time,
    // 0, and the swap's two completion words.
    struct SwapInfo {uint32_t swapID,pad;uint64_t words[5];};
    static_assert(sizeof(SwapInfo)==48,"IOMobileFramebufferLegacy::SwapInfoBlob");
    static constexpr unsigned kSwapInfoRing=6;
    SwapInfo swapInfo[kSwapInfoRing];   // no initializers: IOKit objects are allocated zeroed (see validatedAt)
    unsigned swapInfoRead,swapInfoWrite;
    IOReturn collectCompletionReports(uint32_t swapID,void *,uint32_t *,uint32_t) override {
        auto self=reinterpret_cast<unsigned char *>(this);
        const unsigned char *swap=nullptr;memcpy(&swap,self+kLegacyCurrentSwap,sizeof(swap));
        uint32_t dropped=0;
        if(swap)memcpy(&dropped,swap+kRequestDropReasons,4);
        if(!swap || dropped)return kIOReturnUnsupported;
        SwapInfo &info=swapInfo[swapInfoWrite];
        info={};info.swapID=swapID;
        const uint64_t padSwapTs = padSwapCompletionTime();
        memcpy(&info.words[0],self+kLegacySwapInfoTime,8);
        memcpy(&info.words[2],swap+kRequestSwapInfoA,8);
        uint32_t second=0;memcpy(&second,swap+kRequestSwapInfoB,4);info.words[3]=second;
        uint16_t held=0;memcpy(&held,self+kLegacySwapInfoHeld,2);
        padNotifyRelbuf(swapID, padSwapTs);
        if(held){swapInfoWrite=(swapInfoWrite+1)%kSwapInfoRing;return kIOReturnSuccess;}
        for(;swapInfoRead!=swapInfoWrite;swapInfoRead=(swapInfoRead+1)%kSwapInfoRing)native_legacy_swap_info_dispatch(this,&swapInfo[swapInfoRead]);
        native_legacy_swap_info_dispatch(this,&info);
        return kIOReturnSuccess;
    }
    // The client's async result: the mask, the swap ID and each word the mask asks for (word 1 is the time since its previous
    // notification), as 64-bit values or, with mask bit 31, 32-bit halves; at most 12 values.
    IOReturn doSwapInfoNotify(void *request,const void *blob) override {
        auto r=static_cast<unsigned char *>(request);
        auto info=static_cast<const SwapInfo *>(blob);
        uint32_t mask=0;memcpy(&mask,r+kNotifyMask,4);
        uint64_t last=0;memcpy(&last,r+kNotifyLastTime,8);
        io_user_reference_t args[12]={mask,info->swapID};
        unsigned count=2;
        for(unsigned word=0;word<5;++word) {
            if(!(mask>>word&1))continue;
            const uint64_t value=word==1?info->words[0]-last:info->words[word];
            const unsigned need=mask>>31?2:1;
            if(count+need>12){IOLog("IOMFB Packer put: ran out of space\n");continue;}
            if(need==2){args[count++]=uint32_t(value);args[count++]=value>>32;}
            else args[count++]=value;
        }
        memcpy(r+kNotifyLastTime,&info->words[0],8);
        return nativeSendAsyncResult(reinterpret_cast<io_user_reference_t *>(r+kNotifyAsyncReference),kIOReturnSuccess,args,count,
                                     kIOUserNotifyOptionCanDrop);
    }
    // Swap info notifications (type 3) keep their word mask in the request; the display has no other notification type.
    IOReturn setNotifyTagMaskGated(uint32_t type,void *request,uint32_t mask) override {
        if(type!=3)return kIOReturnBadArgument;
        memcpy(static_cast<unsigned char *>(request)+kNotifyMask,&mask,4);return kIOReturnSuccess;
    }
    // No factory calibration, frame-info trace or CRC on a GOP scanout.
    IOReturn factoryPortal(void *,task_t) override {return kIOReturnUnsupported;}
    IOReturn executeFactoryConfigurations() override {return kIOReturnUnsupported;}
    IOReturn setFrameInfoNotificationState(void *,bool) override {return kIOReturnSuccess;}
    IOReturn notifyCrcReady(uint32_t) override {return kIOReturnSuccess;}
#else
    IOReturn collectCompletionReports(uint32_t,void *,uint32_t *count,uint32_t) override {
        // The original completion helper passes null optional outputs and
        // ignores this IOReturn. GOP exposes no hardware completion telemetry.
        if(count)*count=0;
        return kIOReturnUnsupported;
    }
#endif
    bool consoleReleased=false;
    // The OS's compositor now owns the panel: the kernel console stops drawing into the framebuffer and stays on the serial
    // console, as IOFramebuffer does when the window server takes a Mac's display over. With vc-text=1 (text console on the
    // boot framebuffer), console lines kept landing over the compositor's frames (macOS run35).
    // The kernel's progress meter goes first. macOS starts it when the kernel takes the screen at boot, and its timer draws the
    // next piece of the bar (low on the screen, up to the middle) into the boot framebuffer every 125 ms for about 24 minutes;
    // pausing the console stops neither (vc_progressmeter_task looks at the meter only). A display that went to sleep in that
    // time, which blanks the boot framebuffer and shows it, got a white mark that grew at the bottom centre (kern.progressmeterenable
    // still read 3 an hour and a half after boot). Stopped before the pause, the kernel also cancels the timer.
    void handOffConsole() {
        if(consoleReleased)return;
        consoleReleased=true;
        vc_progress_set(FALSE,0);
        PE_initialize_console(nullptr,kPEDisableScreen);
    }
    bool validateSwap(const OriginalLegacySwapRequest *request) override {
        // Qualified original request fields are packed; use memcpy for each
        // access. Accept only one full-frame, untransformed, nonplanar BGRA
        // surface with real original backing memory. No generic capability
        // or success is supplied for other layer/format/geometry contracts.
        auto bytes=reinterpret_cast<const unsigned char *>(request);
        auto word=[&](unsigned offset){uint32_t value=0;memcpy(&value,bytes+offset,4);return value;};
        OSObject *surface=nullptr;unsigned reason=1;bool accepted=false;PadSwapPlan padAcceptedPlan{};bool padHaveAcceptedPlan=false;
        const unsigned enabled=caiValidateEnabled;
        if(enabled==1 && logicalPM && primary && bootMapping && request) {
            reason=2;
            uint32_t width=0,height=0;getDisplayDimensions(&width,&height);
            PadSwapPlan plan{};
            if(padExtractSwap(request,width,height,padValActive,padValScaled,&plan,&reason)) {
                if(plan.blank) {
                    reason=5;accepted=true;padAcceptedPlan=plan;padHaveAcceptedPlan=true;
                    padRememberValidated(plan);
                } else {
                    reason=4;bool layersOk=true;
                    for(unsigned l=0;l<kPadLayers && layersOk;++l) {
                        if(!plan.layers[l].active || !plan.layers[l].updated) continue;
                        OSObject *ls=plan.layers[l].surface;
                        if(!surface) surface=ls;
                        if(plan.layers[l].video.enabled()) continue;
                        IOMemoryDescriptor *memory=native_legacy_surface_descriptor(ls);
                        const uint32_t format=native_legacy_surface_format(ls),planes=native_legacy_surface_planes(ls);
                        const uint64_t surfW=native_legacy_surface_width(ls),surfH=native_legacy_surface_height(ls);
                        const uint64_t stride=padSurfaceStride(ls),alloc=native_legacy_surface_allocation(ls);
                        const PadScanGeom &g=plan.layers[l].geom;
                        const uint32_t reqW=plan.singleFull?width:(g.sx+g.sw);
                        const uint32_t reqH=plan.singleFull?height:(g.sy+g.sh);
                        const bool fmtOk=plan.singleFull?(nativeScanoutFormat(format,planes) && (format!=0x6c313072u || (stride<=0xffff && !(stride&3) && memory && memory->getLength()<=16384ull*4096))):
                            (nativeDirectRgb(format,planes) && stride<=0xffff && !(stride&3) && stride*reqH<=UINT32_MAX && memory && memory->getLength()<=16384ull*4096);
                        if(surfW>=reqW && surfH>=reqH && fmtOk &&
                           memory && memory->metaCast("IOMemoryDescriptor") &&
                           (native_legacy_surface_bounds(reqW,reqH,stride,alloc,memory->getLength()) && caiHalfFits(format, reqW,reqH,stride,alloc,memory->getLength()))) {
                            if(l==0) countFormat(nativeHalf(format,planes)?2:format==0x26424741?1:0);
                        } else {
                            layersOk=false;
                            if(!nativeScanoutFormat(format,planes)) {countFormat(3);native_legacy_formats[4]=format;}
                            native_legacy_surface_rejected(surfW,surfH,format,planes,stride,alloc,memory?memory->getLength():0);
                        }
                    }
                    if(layersOk) {
                        reason=0;accepted=true;padAcceptedPlan=plan;padHaveAcceptedPlan=true;
                        padRememberValidated(plan);
                        if(plan.singleFull) __atomic_fetch_add(&opd2404_dpu_detach_stats[0],1u,__ATOMIC_RELAXED);
                        else if(plan.activeMask==3u) __atomic_fetch_add(&opd2404_dpu_detach_stats[32],1u,__ATOMIC_RELAXED);
                        else __atomic_fetch_add(&opd2404_dpu_detach_stats[1],1u,__ATOMIC_RELAXED);
                        if(!plan.singleFull) {
                            if(plan.layers[0].active && plan.layers[0].updated) {
                                OSObject *s0=plan.layers[0].surface;
                                const PadScanGeom &g0=plan.layers[0].geom;
                                opd2404_dpu_detach_stats[12]=g0.sx;opd2404_dpu_detach_stats[13]=g0.sy;
                                opd2404_dpu_detach_stats[14]=g0.sw;opd2404_dpu_detach_stats[15]=g0.sh;
                                opd2404_dpu_detach_stats[16]=g0.dx;opd2404_dpu_detach_stats[17]=g0.dy;
                                opd2404_dpu_detach_stats[18]=g0.dw;opd2404_dpu_detach_stats[19]=g0.dh;
                                opd2404_dpu_detach_stats[20]=static_cast<uint32_t>(native_legacy_surface_width(s0));
                                opd2404_dpu_detach_stats[21]=static_cast<uint32_t>(native_legacy_surface_height(s0));
                                opd2404_dpu_detach_stats[22]=native_legacy_surface_format(s0);
                                opd2404_dpu_detach_stats[23]=static_cast<uint32_t>(padSurfaceStride(s0));
                            }
                            if(plan.layers[1].active && plan.layers[1].updated) {
                                OSObject *s1=plan.layers[1].surface;
                                const PadScanGeom &g1=plan.layers[1].geom;
                                opd2404_dpu_detach_stats[34]=static_cast<uint32_t>(native_legacy_surface_width(s1));
                                opd2404_dpu_detach_stats[35]=static_cast<uint32_t>(native_legacy_surface_height(s1));
                                opd2404_dpu_detach_stats[36]=g1.sx;opd2404_dpu_detach_stats[37]=g1.sy;
                                opd2404_dpu_detach_stats[38]=g1.sw;opd2404_dpu_detach_stats[39]=g1.sh;
                                opd2404_dpu_detach_stats[40]=g1.dx;opd2404_dpu_detach_stats[41]=g1.dy;
                                opd2404_dpu_detach_stats[42]=g1.dw;opd2404_dpu_detach_stats[43]=g1.dh;
                            }
                        }
                    }
                }
            }
        }
        if(!accepted && reason==2 && !surface && enabled==1) {
            // No surface in any slot and every updated layer disabled over black: present a blank screen.
            OSObject *none[4]={};memcpy(none,bytes+kRequestSurfaces,sizeof(none));
            uint32_t width=0,height=0;getDisplayDimensions(&width,&height);
            bool options=true;for(unsigned offset=kRequestOptions;offset<=kRequestOptions+8;offset+=4)options=options && word(offset)==0;
            if(!none[0] && !none[1] && !none[2] && !none[3] && width && height && options &&
               word(kRequestDims)==width && word(kRequestDims+4)==height && native_legacy_blank_state(word(kRequestMasks),word(kRequestMasks+4),word(kRequestMasks+8))) {
                reason=5;accepted=true;
            }
        }
        if(accepted){
            if (primary) handOffConsole();
            const unsigned depth=addValidated(request,padHaveAcceptedPlan ? &padAcceptedPlan : nullptr);
            stat(0);note(1,-1,request);
            if(depth>native_legacy_swapstat[15])native_legacy_swapstat[15]=depth;
        }
        else { removeValidated(request); padRecordRejectedSwap(request, reason); }
        native_legacy_swap_validation_observed(accepted,reason,request,surface);return accepted;
    }
    // The original slot-188 caller passes a uint32_t output and consumes an
    // IOReturn. Its implementation assumes an AppleARMIODevice provider.
    // Query our actual generic provider instead; GOP supplies no dot pitch.
    IOReturn getDotPitch(uint32_t *pitch) override {
        if(!pitch)return kIOReturnBadArgument;
        *pitch=0;IOService *provider=getProvider();
        if(provider) {
            if(OSObject *property=provider->getProperty("dot-pitch")) {
                if(OSData *data=OSDynamicCast(OSData,property)) {
                    if(data->getLength()==sizeof(*pitch)) { memcpy(pitch,data->getBytesNoCopy(),sizeof(*pitch)); return kIOReturnSuccess; }
                } else if(OSNumber *num=OSDynamicCast(OSNumber,property)) {
                    *pitch=num->unsigned32BitValue(); return kIOReturnSuccess;
                }
            }
        }
        uint32_t w=0, h=0;
        getDisplayDimensions(&w, &h);
        if((w==3000 && h==2120) || (w==2120 && h==3000)) { *pitch=305u; return kIOReturnSuccess; }
        return provider ? kIOReturnNotFound : kIOReturnNotReady;
    }
    // Selector 74 enumerates optional frame-info trace keys, not display
    // modes. This backend implements no trace-key subscription contract.
    IOReturn supportedFrameInfo(uint32_t,uint32_t *count,char *key,uint32_t *mask) override {
#if PAD_DPU_COMMIT_ACTIVE
        __atomic_store_n(&caiFrameInfoSeen, 1u, __ATOMIC_RELAXED);
#endif
        if(!count || !key || !mask)return kIOReturnBadArgument;
        *count=0;*mask=0;bzero(key,64);return kIOReturnUnsupported;
    }
    IOReturn newUserClient(task_t task,void *security,UInt32 type,IOUserClient **client) override {
        native_legacy_client_enter(task,type);
        IOReturn status=IOMobileFramebufferLegacy::newUserClient(task,security,type,client);
        native_legacy_client_observed(status,status==kIOReturnSuccess && client?*client:nullptr);return status;
    }
    __attribute__((minsize)) bool startHardware() override {
        unsigned enabled=0;
        PE_parse_boot_argn("offline-legacy-gop",&enabled,sizeof(enabled));
        if(enabled!=1)return false;
        PE_Video video={};IOService *provider=getProvider();
        if(!provider || PE_current_console(&video) || !video.v_baseAddr ||
           !video.v_width || !video.v_height || video.v_depth!=32 || video.v_rotate ||
           video.v_width>16384 || video.v_height>16384 || video.v_rowBytes<video.v_width*4 ||
           video.v_rowBytes>UINT64_MAX/video.v_height)return false;
        IOMemoryMap *mapping=provider->mapDeviceMemoryWithIndex(0,kIOMapWriteCombineCache);
        if(!mapping)return false;
        bool valid=mapping->getVirtualAddress() && mapping->getPhysicalAddress()==video.v_baseAddr &&
                   mapping->getLength()==video.v_rowBytes*video.v_height;
        if(valid) {
            installBootDimensions((uint32_t)video.v_width,(uint32_t)video.v_height);
            uint32_t width=0,height=0;getDisplayDimensions(&width,&height);
            valid=width==video.v_width && height==video.v_height;
            if(valid) {
                OSSafeReleaseNULL(bootMapping);bootMapping=mapping;mapping=nullptr;primary=(video.v_display<=1);
                padSelectRefresh();
                padReserveTail();
                valid=native_legacy_gop_mapping_observed(this,bootMapping,width,height);
#if defined(NATIVE_LEGACY_DEFAULT_SURFACE) && NATIVE_LEGACY_DEFAULT_SURFACE
                // The family calls its void slot 316 after startHardware. Our backend supplies the client's default surface.
                if(valid)valid=installDefaultSurface(width,height);
#endif
#if defined(NATIVE_LEGACY_MACOS) && NATIVE_LEGACY_MACOS
                if(valid && !publishDisplayAttributes(width,height))IOLog("NativeLegacyDisplay: display attributes not published\n");
                if(valid)publishDisplayContainer(width,height);
                // The panel is always connected: reported plugged in, as Apple's virtual-machine display does in start_hardware. While the
                // state stays unplugged, WindowServer keeps this display disabled and composites a virtual main display (macOS-DroidVM).
                if(valid)native_legacy_hotplug_notify(this,1);
#else
                if(valid && primary && width==3000 && height==2120) {
                    unsigned legacy=0;
                    if(!PE_parse_boot_argn("cai-kbd-compat",&legacy,sizeof(legacy)) || legacy!=1) {
                        char text[37];caiPanelIdentity(text);
                        const bool linked=!getProperty("IOMFBUUID") && setProperty("IOMFBUUID",text);
                        IOLog("cai-link: device=0 linked=%u usage=0\n",unsigned(linked));
                    }
                }
#endif
            }
        }
        OSSafeReleaseNULL(mapping);return valid;
    }
#if defined(NATIVE_LEGACY_MACOS) && NATIVE_LEGACY_MACOS
    static bool putNumber(OSDictionary *d,const char *key,uint64_t value,unsigned bits=32) {
        OSNumber *n=OSNumber::withNumber(value,bits);bool ok=n && d->setObject(key,n);OSSafeReleaseNULL(n);return ok;
    }
    static bool putString(OSDictionary *d,const char *key,const char *value) {
        OSString *v=OSString::withCString(value);bool ok=v && d->setObject(key,v);OSSafeReleaseNULL(v);return ok;
    }
    static OSDictionary *point(uint32_t x,uint32_t y) {
        OSDictionary *d=OSDictionary::withCapacity(3);
        if(d && (!putNumber(d,"X",x) || !putNumber(d,"Y",y)))OSSafeReleaseNULL(d);
        return d;
    }
    static bool putPoint(OSDictionary *d,const char *key,uint32_t x,uint32_t y) {
        OSDictionary *v=point(x,y);bool ok=v && d->setObject(key,v);OSSafeReleaseNULL(v);return ok;
    }
    // The display as macOS reads it: one timing element and one color element, the display attributes, the transport and the
    // source and scaling limits, as the virtual-machine display (AppleParavirtDisplay) publishes them for its single mode.
    // What is measured: the active size is the GOP mode this backend scans out, the refresh rate is the rate of its own refresh
    // tick (vsync=, 60 by default). What is derived: the blanking, from the CVT reduced-blanking rule for that size (a GOP display
    // has no timing generator), and the pixel clock from it. The color element is 8-bit RGB SDR with sRGB chromaticities. The
    // physical size comes only from the provider's dot pitch; without one it is left out, as no panel size is known here.
    bool publishDisplayAttributes(uint32_t width,uint32_t height) {
        unsigned hz=native_legacy_refresh_hz();if(!hz || hz>240)hz=60;
        uint8_t timingData[80]={};
        uint32_t hTotal=width+160,vTotal=height+23;
        auto word=[&](unsigned offset,uint32_t value){memcpy(timingData+offset,&value,4);};
        word(4,hTotal);word(8,width);word(12,32);word(16,80);word(20,48);word(28,1);
        word(36,vTotal);word(40,height);word(44,6);word(48,14);word(52,3);word(56,hz<<16);
        word(68,(uint32_t)((uint64_t)hTotal*vTotal*hz));
        OSObject *timing=native_legacy_ioav_timing(timingData,2,4);
        OSObject *color=native_legacy_ioav_color(2,8,0,0,0,16,false,nullptr,nullptr,nullptr,nullptr);
        OSDictionary *attributes=OSDictionary::withCapacity(16),*product=OSDictionary::withCapacity(8),*chromaticity=OSDictionary::withCapacity(3);
        OSDictionary *white=point(20493,21561),*transport=OSDictionary::withCapacity(2),*source=OSDictionary::withCapacity(5),*scaling=OSDictionary::withCapacity(2);
        OSArray *colors=OSArray::withCapacity(1),*timings=OSArray::withCapacity(1),*timingColors=OSArray::withCapacity(1);
        bool done=false;
        do {
            if(!timing || !color || !attributes || !product || !chromaticity || !white || !transport || !source || !scaling ||
               !colors || !timings || !timingColors)break;
            auto ident=[](OSObject *element,uint64_t id){
                auto base=reinterpret_cast<uint8_t *>(element);uint32_t score=(uint32_t)id;
                memcpy(base+kIOAVElementID,&id,8);memcpy(base+kIOAVElementScore,&score,4);
            };
            ident(color,kDisplayColorID);ident(timing,kDisplayTimingID);
            if(!colors->setObject(color) || !timingColors->setObject(color) || !padPublishColorElements(colors,timingColors) || !timings->setObject(timing))break;
            native_legacy_ioav_timing_colors(timing,timingColors);
            if (!padPublishPanelTimings(timings,timingColors,timingData,width,height,hz)) break;
            if(!putString(product,"ManufacturerID","UNX") || !putNumber(product,"ProductID",0) || !putNumber(product,"SerialNumber",0) ||
               !putString(product,"ProductName","UniXNU Display"))break;
            auto pQ16=[](uint32_t v){return uint32_t((uint64_t(v)*65536ull+25000ull)/50000ull);};
            if(!putPoint(chromaticity,"Red",pQ16(padPanelPrimaries[2]),pQ16(padPanelPrimaries[3])) ||
               !putPoint(chromaticity,"Green",pQ16(padPanelPrimaries[4]),pQ16(padPanelPrimaries[5])) ||
               !putPoint(chromaticity,"Blue",pQ16(padPanelPrimaries[6]),pQ16(padPanelPrimaries[7])) || !putNumber(white,"Gamma",144179))break;
            if(!attributes->setObject("SupportsPQEOTF",kOSBooleanFalse) || !attributes->setObject("ProductAttributes",product) ||
               !attributes->setObject("Chromaticity",chromaticity) || !attributes->setObject("DefaultColorSpaceIsSRGB",kOSBooleanTrue) ||
               !attributes->setObject("DefaultWhitePoint",white) || !attributes->setObject("SupportsStandby",kOSBooleanTrue) ||
               !putNumber(attributes,"ContinuousFrequencySupport",3) ||
               !putNumber(attributes,"NativeFormatHorizontalPixels",width) || !putNumber(attributes,"NativeFormatVerticalPixels",height) ||
               !putNumber(attributes,"PreciseAspectRatio",((uint64_t)width<<16)/height))break;
            uint32_t pitch=0;
            if(getDotPitch(&pitch)==kIOReturnSuccess && pitch) {
                // Dot pitch in dots per inch; image size in centimetres.
                if(!putNumber(attributes,"MaxHorizontalImageSize",(width*254ULL/pitch+50)/100) ||
                   !putNumber(attributes,"MaxVerticalImageSize",(height*254ULL/pitch+50)/100))break;
            }
            if(!putString(transport,"Upstream","Other") || !putString(transport,"Downstream","Other"))break;
            if(!putNumber(source,"MaxSrcBufferWidth",16384) || !putNumber(source,"MaxSrcBufferHeight",16384) ||
               !putNumber(source,"MaxSrcRectWidth",8192) || !putNumber(source,"MaxSrcRectTotal",0) ||
               !putNumber(source,"IOMFBMaxCompressedSizeInBytes",64u*1024u*1024u) ||
               !putNumber(source,"IOMFBCompressionSupport",1) ||
               !putNumber(source,"IOMFBAsyncRGBCompressionSupport",0))break;
            if(!putNumber(scaling,"RGBLayer_MinScaleFraction",4) || !putNumber(scaling,"RGBLayer_MaxScale",4) || !putNumber(scaling,"YUVLayer_MinScaleFraction",4) || !putNumber(scaling,"YUVLayer_MaxScale",4))break;
            done=setProperty("DisplayAttributes",attributes) && setProperty("Transport",transport) && setProperty("ColorElements",colors) &&
                 setProperty("TimingElements",timings) && padPublishPreferred(timing) && setDigitalOutMode(kDisplayColorID,kDisplayTimingID)==kIOReturnSuccess && setProperty("IOMFBMaxSrcPixels",source) && setProperty("IOMFBScalingLimits",scaling);
        } while(false);
        OSSafeReleaseNULL(attributes);OSSafeReleaseNULL(product);OSSafeReleaseNULL(chromaticity);OSSafeReleaseNULL(white);
        OSSafeReleaseNULL(transport);OSSafeReleaseNULL(source);OSSafeReleaseNULL(scaling);OSSafeReleaseNULL(colors);
        OSSafeReleaseNULL(timings);OSSafeReleaseNULL(timingColors);OSSafeReleaseNULL(color);OSSafeReleaseNULL(timing);
        return done;
    }
    // The display's container identifier, as macOS ties a touch screen to its display: WindowServer (WSHIDDisplayEventListener) takes
    // a digitizer's kUSBContainerID string as a UUID and finds the display whose CoreDisplay container ID equals it
    // (CGXDisplayDeviceWithContainerID). CoreDisplay reads that ID (IODisplayCreateInfoDictionary, "ContainerID") from the IODisplayEDID of
    // the first IODisplay at or below the display's service: the Container ID data block (tag 0x29, revision 0, 16 bytes) of a
    // DisplayID extension (tag 0x70). So a display object of the original IOGraphicsFamily class, never started or registered (no
    // IOGraphics display behavior), sits below this framebuffer with a 256-byte EDID: a base block describing the scanned-out mode
    // (the same derived timing as the timing element) and that extension. The touch screen (ShengHidInput) publishes the same UUID.
    static void containerID(uint8_t uuid[16]) {
        // FNV-1a of /chosen/unique-chip-id, then of the label; name-based (version 5 bits), RFC 4122 variant. The touch device makes it the
        // same way (NativeHidInput.cpp); without a chip id both use the label alone.
        uint64_t seed=0;
        if(IORegistryEntry *chosen=IORegistryEntry::fromPath("/chosen",gIODTPlane)) {
            OSData *id=OSDynamicCast(OSData,chosen->getProperty("unique-chip-id"));
            if(id && id->getLength()>=sizeof(seed))memcpy(&seed,id->getBytesNoCopy(),sizeof(seed));
            chosen->release();
        }
        static const char label[]="builtin-display-container";
        uint64_t h=0xcbf29ce484222325ull;
        for(unsigned i=0;i<8;++i)h=(h^((seed>>(8*i))&0xff))*0x100000001b3ull;
        for(unsigned half=0;half<2;++half) {
            for(const char *c=label;*c;++c)h=(h^(uint8_t)*c)*0x100000001b3ull;
            h=(h^half)*0x100000001b3ull;
            for(unsigned i=0;i<8;++i)uuid[half*8+i]=(uint8_t)(h>>(8*i));
        }
        uuid[6]=(uint8_t)((uuid[6]&0x0f)|0x50);uuid[8]=(uint8_t)((uuid[8]&0x3f)|0x80);
    }
    void publishDisplayContainer(uint32_t width,uint32_t height) {
        uint8_t edid[256]={};
        static const uint8_t header[8]={0x00,0xff,0xff,0xff,0xff,0xff,0xff,0x00};
        memcpy(edid,header,8);
        edid[8]=0x55;edid[9]=0xd8;            // manufacturer "UNX", as the display attributes' ManufacturerID
        edid[10]=0x01;                         // product 1
        edid[17]=2026-1990;edid[18]=1;edid[19]=4;   // EDID 1.4
        edid[20]=0xa0;                         // digital, 8 bits per color
        uint32_t pitch=0;
        uint32_t widthMm=0,heightMm=0;
        if(getDotPitch(&pitch)==kIOReturnSuccess && pitch){widthMm=(uint32_t)(width*254ULL/pitch/10);heightMm=(uint32_t)(height*254ULL/pitch/10);}
        edid[21]=(uint8_t)((widthMm+5)/10>255?255:(widthMm+5)/10);edid[22]=(uint8_t)((heightMm+5)/10>255?255:(heightMm+5)/10);
        edid[23]=120;                          // gamma 2.2
        edid[24]=0x06;                         // RGB 4:4:4; the preferred timing is the native mode
        static const uint8_t srgb[10]={0xee,0x91,0xa3,0x54,0x4c,0x99,0x26,0x0f,0x50,0x54};
        memcpy(edid+25,srgb,10);
        for(unsigned i=38;i<54;++i)edid[i]=0x01;   // no standard timings
        // Detailed timing: the derived reduced-blanking timing of publishDisplayAttributes (blanking 160 x 23, sync 32 x 6, front 48 x 3).
        unsigned hz=native_legacy_refresh_hz();if(!hz || hz>240)hz=60;
        const uint32_t hBlank=160,vBlank=23,hFront=48,hSync=32,vFront=3,vSync=6;
        
    const uint64_t totalPixels=uint64_t(width+hBlank)*(height+vBlank);
    const bool extendedTiming=totalPixels*hz/10000>0xffff;
    const uint64_t clock=totalPixels*(extendedTiming ? 60 : hz)/10000;
        uint8_t *d=edid+54;
        d[0]=(uint8_t)clock;d[1]=(uint8_t)(clock>>8);
        d[2]=(uint8_t)width;d[3]=(uint8_t)hBlank;d[4]=(uint8_t)(((width>>8)&0xf)<<4|((hBlank>>8)&0xf));
        d[5]=(uint8_t)height;d[6]=(uint8_t)vBlank;d[7]=(uint8_t)(((height>>8)&0xf)<<4|((vBlank>>8)&0xf));
        d[8]=(uint8_t)hFront;d[9]=(uint8_t)hSync;d[10]=(uint8_t)((vFront&0xf)<<4|(vSync&0xf));d[11]=0;
        d[12]=(uint8_t)widthMm;d[13]=(uint8_t)heightMm;d[14]=(uint8_t)(((widthMm>>8)&0xf)<<4|((heightMm>>8)&0xf));
        d[17]=0x1a;                            // digital separate sync, h- v+ (CVT reduced blanking)
        static const uint8_t name[18]={0,0,0,0xfc,0,'U','n','i','X','N','U','\n',' ',' ',' ',' ',' ',' '};
        memcpy(edid+72,name,18);
        for(unsigned at=90;at<126;at+=18)edid[at+3]=0x10;   // dummy descriptors
        edid[126]=1;
        uint8_t *x=edid+128;
        x[0]=0x70;x[1]=0x20;x[2]=19;x[3]=0;x[4]=0;   // DisplayID 2.0 section: 19 bytes of data blocks
        x[5]=0x29;x[6]=0;x[7]=16;containerID(x+8);
        
    if (extendedTiming) {
        // DisplayID 2.0 Type VII has a 24-bit clock in kHz. Append it
        // alongside the existing container ID. The base DTD carries 60 Hz.
        uint8_t *timing=x+24;
        timing[0]=0x22; timing[1]=0; timing[2]=20;
        const uint32_t khz=(totalPixels*hz+500)/1000-1;
        timing[3]=khz; timing[4]=khz>>8; timing[5]=khz>>16; timing[6]=0x80;
        const unsigned fields[]={width-1,hBlank-1,hFront-1,hSync-1,
                                 height-1,vBlank-1,(vFront-1)|0x8000,vSync-1};
        for (unsigned i=0; i<8; ++i) {
            timing[7+i*2]=fields[i]; timing[8+i*2]=fields[i]>>8;
        }
        x[2]+=23;
    }
    unsigned sum=0, end=5+x[2];
    for(unsigned i=1;i<end;++i)sum+=x[i];
    x[end]=(uint8_t)(0x100-(sum&0xff));
        for(unsigned block=0;block<2;++block) {
            unsigned total=0;for(unsigned i=0;i<127;++i)total+=edid[block*128+i];edid[block*128+127]=(uint8_t)(0x100-(total&0xff));
        }
        // The display's UUID, read by QuartzCore's IOMFB display (IOMobileFramebufferCopyProperty "IOMFBUUID", a string) before it makes
        // one up. WindowServer ties a touch screen to the display whose UUID is the digitizer's "displayUUID" property
        // (WSHIDDisplayEventListener::handle_digitizer_added; macOS run41: "no usable displayUUID property; treating as no digitizer
        // added"), so the framebuffer gives the one the touch device publishes: the container UUID.
        {
            uint8_t u[16];containerID(u);char text[37];
            snprintf(text,sizeof(text),"%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X",u[0],u[1],u[2],u[3],u[4],u[5],u[6],u[7],
                     u[8],u[9],u[10],u[11],u[12],u[13],u[14],u[15]);
            setProperty("IOMFBUUID",text);
        }
        OSData *data=OSData::withBytes(edid,sizeof(edid));
        if(!data)return;
        setProperty("NativeDisplayEDID",data);   // kept for the worker below, which attaches the display object
        data->release();
        retain();
        thread_t thread=nullptr;
        if(kernel_thread_start(attachDisplayObject,this,&thread)==KERN_SUCCESS)thread_deallocate(thread);
        else release();
    }
    // The IODisplay class is IOGraphicsFamily's, loaded here if nothing has loaded it yet (outside the framebuffer's start).
    static void attachDisplayObject(void *context,wait_result_t) {
        NativeLegacyDisplay *self=static_cast<NativeLegacyDisplay *>(context);
        const OSReturn loaded=OSKextLoadKextWithIdentifier("com.apple.iokit.IOGraphicsFamily");
        OSObject *object=(loaded==kOSReturnSuccess || loaded==kOSKextReturnStartStopError)?OSMetaClass::allocClassWithName("IODisplay"):nullptr;
        IOService *display=OSDynamicCast(IOService,object);
        OSData *edid=OSDynamicCast(OSData,self->getProperty("NativeDisplayEDID"));
        bool attached=false;
        if(display && edid && display->init()) {
            const uint8_t *bytes=static_cast<const uint8_t *>(edid->getBytesNoCopy());
            display->setProperty("IODisplayEDID",edid);
            display->setProperty("DisplayVendorID",(unsigned long long)(bytes[8]<<8|bytes[9]),32);
            display->setProperty("DisplayProductID",(unsigned long long)(bytes[10]|bytes[11]<<8),32);
            display->setName("NativeDisplay");
            attached=display->attach(self);
        }
        IOLog("NativeLegacyDisplay: display object %s (kext %d)\n",attached?"attached":"not attached",(int)loaded);
        OSSafeReleaseNULL(object);
        self->release();
        thread_terminate(current_thread());
    }
    // Family slots whose IOMobileFramebufferLegacy code answers kIOReturnUnsupported and that macOS's display clients call to bring
    // the display up, implemented as the virtual-machine display does. The mode is the one color and timing element published
    // above; the active size stays the GOP mode the backend scans out.
    uint32_t colorRemapMode=6;   // what the family's get_color_remap_mode answers before any change
// SPDX-License-Identifier: BSD-2-Clause-Patent
    IOReturn getDigitalModeBlock(task_t, uint32_t block, uint32_t offset,
        const uint64_t *, uint32_t parameterCount, uint8_t *output, size_t length) const override
    {
        // macOS IOMobileFramebufferGetDigitalOutMode uses the fixed 44-byte block 65.
        if (block != 65)
            return kIOReturnUnsupported;
        uint32_t mode[11] = {0, kDisplayColorID, kDisplayTimingID};
#ifdef OPD2404_DIRECT_GOP
        if (padDsiHost[0] && padDsiHost[1]) mode[2] = padTimingId(padActivePanelHz);
#endif
        if (offset != 0 || parameterCount != 0 || !output || length != sizeof mode)
            return kIOReturnBadArgument;
        if (!primary || !bootMapping)
            return kIOReturnNotReady;
        memcpy(output, mode, sizeof mode);
        return kIOReturnSuccess;
    }

    IOReturn setDigitalOutMode(uint32_t colorID,uint32_t timingID) override {
        if (IOReturn crc=padSelectColorId(colorID)) return crc;
        if (IOReturn rc=padSelectTimingId(timingID)) return rc;
        uint32_t width=0,height=0;getDisplayDimensions(&width,&height);
        setProperty("DisplayWidth",width,32);setProperty("DisplayHeight",height,32);setProperty("DPTimingModeId",timingID,32);
        return kIOReturnSuccess;
    }
    IOReturn setDisplayDevice(uint32_t) override {return kIOReturnSuccess;}

    IOReturn setColorRemapMode(uint32_t mode) override {colorRemapMode=mode;return kIOReturnSuccess;}
    IOReturn getColorRemapMode(uint32_t *mode) override {if(!mode)return kIOReturnBadArgument;*mode=colorRemapMode;return kIOReturnSuccess;}

#endif
#define LEAF(n) __attribute__((noreturn,noinline)) void opaque##n() override { native_legacy_backend_guard(n,this,__builtin_return_address(0)); }
    NATIVE_LEGACY_LEAVES(LEAF)
#undef LEAF
};
OSDefineMetaClassAndStructors(NativeLegacyDisplay,IOMobileFramebufferLegacy)
extern "C" void native_legacy_direct_snapshot(void) {if(gDirectDisplay)gDirectDisplay->snapshot();}
IOService *native_legacy_display_allocate(void) {return new NativeLegacyDisplay;}
extern "C" void native_legacy_gpu_complete(void *display,int status) {if(display)static_cast<NativeLegacyDisplay *>(display)->gpuComplete(status);}
