#include <stdint.h>
extern "C" volatile uint32_t native_touch_contacts;
extern "C" int opd2404_panel_active_hz;
extern "C" bool opd2404_gop_asleep(void);
#include <IOKit/IOLocks.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSDictionary.h>
static void caiInitPhases();
extern "C" void cai_board_status();
extern "C" void cai_display_sample();
// SPDX-License-Identifier: BSD-2-Clause-Patent
// caihong (SM8650 / Adreno 750v2, gen7-9-1, chip_id 0x43051401) kernel GPU bring-up
// grafted onto UniXNU's chip-agnostic Adreno ABI v2 backend (drivers/Adreno740).
//
// Boot-arg: gpu-power=<mode>
//   0 : disabled (default)
//   3 : GCC + GPUCC CX GDSC (0x9108/0x9168) + SMMU vote clock
//   6 : + GPLL0 votes + PLL0/PLL1 + HUB 200 MHz + GMU 260 MHz + GMU branch clocks
//   7 : + GMU SMMU bank 2 (SID 5) + SM8650 GMU cold-start (gmu_gen70900.bin) + HFI host profile
//   8 : + HFI GX perf/bw vote + OOB GPU_SET -> GX power-on
//   9 : + GPU SMMU bank 0 (SID 0/1) + SQE/AQE load + gen7-9-1 hw_init + Ring/CP_INIT +
//         CP_MEM_WRITE canary + ZAP PAS13 (0x9b09a000) + GPU IRQ/Timer + native_adreno_publish (ABI v2)
//         + optional publishMetal() when gpu-metal=1
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <libkern/c++/OSSharedPtr.h>
#include <pexpert/pexpert.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <kern/thread_call.h>
#include <kern/locks.h>
#include <sys/systm.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "GpuPowerBoard.h"
#include "adreno750/giulia_gpu_firmware.h"
#include "adreno750/giulia_gpu_memory.h"
#include "adreno750/giulia_gpu_hfi.h"
#include "adreno750/GpuGen7Table.h"
#include "adreno750/GpuHfiTables.h"
#include "ShengGmuCommandDb.h"
#include "ShengGmuCommandDbSource.h"
#include "PadA750DcvsSource.h"
extern "C" { volatile uint32_t native_gpu_dcvs[15]; }

#include "ArmSmmu4K.h"
#include "ArmSmmu4KProgram.h"
#include "AdrenoPM4.h"
#include "NativeAdrenoABI.h"
#include "NativeAdrenoGmuContext.h"
#include "NativeAdrenoGpuContext.h"
#include "NativeAdrenoMemory.h"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include "NativeAdrenoPool.h"
extern "C" void padInitA750SlabPool();
extern "C" volatile uint32_t native_adreno_pool_state[12], native_adreno_pool_views[5];
extern "C" volatile uint32_t native_adreno_pool_fallbacks[8];
#include "NativeAdrenoRing.h"
#include "NativeAdrenoCpInit.h"
#include "NativeAdrenoSubmit.h"
#include "NativeAdrenoTimer.h"
#include "NativeAdrenoVm.h"
#include "NativeAdrenoUserClient.h"

extern "C" {
IOReturn NativeAdrenoGpuContextBringup(volatile uint8_t *, size_t, unsigned, unsigned, unsigned, unsigned, unsigned,
    unsigned, void (*)(uint32_t), NativeAdrenoGmuContextReport *) __attribute__((weak));
IOReturn NativeAdrenoGpuContextBuffers(NativeAdrenoGpuBuffer out[GpuBufferCount]) __attribute__((weak));
NativeAdrenoVm *NativeAdrenoGpuContextVm(void) __attribute__((weak));
unsigned NativeAdrenoGpuContextInputBits(void) __attribute__((weak));

IOReturn native_adreno_publish(NativeAdrenoVm *, NativeAdrenoSubmit *, NativeAdrenoRing *,
    const NativeAdrenoRingClock *, const NativeAdrenoTimer *, const NativeAdrenoAbiDeviceInfo *,
    uint32_t, uint32_t) __attribute__((weak));
uint32_t native_adreno_publish_stats(uint32_t *) __attribute__((weak));
IOService *native_adreno_published_service(void) __attribute__((weak));
void native_adreno_set_restart(NativeAdrenoRestart, void *) __attribute__((weak));
void native_adreno_gpu_interrupt(uint32_t status) __attribute__((weak));

void native_adreno_accelerator_static_init(void) __asm__("__GLOBAL__sub_I_NativeAdrenoAccelerator.cpp") __attribute__((weak));
IOService *native_adreno_accelerator_allocate(void) __attribute__((weak));
unsigned native_adreno_accelerator_instance_size(void) __attribute__((weak));
kern_return_t OSKextLoadKextWithIdentifier(const char *);
extern kmod_info_t g_kernel_kmod_info;

IOReturn armcpu_spi_attach(uint32_t intid, bool edge, void (*handler)(void *), void *context,
    uint32_t *readback, uint64_t *router) __attribute__((weak));
int get_preemption_level(void);
boolean_t ml_get_interrupts_enabled(void);
boolean_t ml_at_interrupt_context(void);

extern const uint8_t native_adreno_firmware_image[] __attribute__((weak));
extern const uint64_t native_adreno_firmware_image_size __attribute__((weak));
extern const uint8_t native_adreno_sqe_firmware_image[] __attribute__((weak));
extern const uint64_t native_adreno_sqe_firmware_image_size __attribute__((weak));
extern const uint8_t native_adreno_aqe_firmware_image[] __attribute__((weak));
extern const uint64_t native_adreno_aqe_firmware_image_size __attribute__((weak));
extern const uint8_t native_adreno_zap_image[] __attribute__((weak));
extern const uint64_t native_adreno_zap_image_size __attribute__((weak));

extern volatile uint32_t native_adreno_wc_enabled __attribute__((weak));
extern volatile uint32_t native_adreno_owned_coherent __attribute__((weak));
extern volatile uint32_t native_adreno_io_coherent __attribute__((weak));
extern volatile uint32_t native_adreno_cp_aperture[4] __attribute__((weak));
extern volatile uint32_t native_adreno_cp_check[6] __attribute__((weak));
extern volatile uint32_t native_adreno_mount_fail[4] __attribute__((weak));
extern volatile uint32_t native_adreno_table_switches[8] __attribute__((weak));
extern volatile uint64_t native_adreno_fence_phys __attribute__((weak));
// Shared diagnostic status for boot log / on-screen inspection (matches BootLog.c [40][52]).
volatile uint32_t native_gpu_power_stage = 0;
volatile char native_gpu_row_log[40][52];
volatile uint32_t native_gpu_row_count = 0;
char caihong_gpu_status_line[160] = "gpu=off";
}

namespace {

constexpr uint64_t kSmmuWindow = 0x40000;
constexpr uint64_t kGpuWindow = 0x40000;
constexpr uint64_t kRsccPhys = 0x03d50000ULL, kRsccSize = 0x1000;
constexpr uint64_t kGmuPhys  = 0x03d69000ULL, kGmuSize  = 0x28000; // covers 0x3d69000..0x3d90fff (ITCM, DTCM, CX, AO)
constexpr uint64_t kPdcPhys  = 0x0b284000ULL, kPdcSize  = 0x1000;

constexpr uint64_t kZapPhys = 0x9b09a000ULL;
constexpr uint64_t kZapBytes = 0x2000;
constexpr uint32_t kGpuPasId = 13;
constexpr uint32_t kGpuSpiIntid = 32u + 0x12cu; // GIC SPI 300 (0x12c) -> INTID 332

constexpr uint32_t kGmuBank = 2; // SM8650 GMU context bank
constexpr uint32_t kGmuSid  = 5; // SM8650 GMU stream ID

constexpr uint64_t kAqeOffsetInSqeBuf = 0x20000; // Inside 192 KiB gGpuBuffers[0]

// Hardware MMIO maps (retained for lifetime of kernel).
OSSharedPtr<IOMemoryMap> gMaps[5]; // GPB windows: GCC_GPU, GCC_VOTE, GPUCC, SMMU, GPU
volatile uint8_t *gVa[5] = {};
OSSharedPtr<IOMemoryMap> gRsccMap, gGmuMap, gPdcMap;
volatile uint8_t *gRsccVa = nullptr, *gGmuVa = nullptr, *gPdcVa = nullptr;

// GMU SMMU bank 2 memory allocations (5 fw reservations + HFI + LOG + VRB + tables + zero page).
constexpr unsigned kGmuMaxAllocs = 10;
NativeAdrenoMemory gGmuAllocs[kGmuMaxAllocs];
OSSharedPtr<IOMemoryMap> gGmuAllocMaps[kGmuMaxAllocs];
volatile uint8_t *gGmuAllocVa[kGmuMaxAllocs] = {};
uint64_t gGmuAllocPhys[kGmuMaxAllocs] = {};
uint32_t gGmuAllocIova[kGmuMaxAllocs] = {};
uint32_t gGmuAllocBytes[kGmuMaxAllocs] = {};
unsigned gGmuAllocCount = 0;
int gHfiAllocIdx = -1;
NativeAdrenoMemory gGmuTables;
NativeAdrenoMemory gGmuZeroPage;
uint32_t gHfiSeq = 1;

// GPU SMMU bank 0 buffers, ring, submit, timer, ZAP metadata.
NativeAdrenoGpuBuffer gGpuBuffers[GpuBufferCount] = {};
OSSharedPtr<IOMemoryMap> gGpuMaps[GpuBufferCount];
volatile uint8_t *gGpuCpu[GpuBufferCount] = {};
NativeAdrenoRing gRing;
// SPDX-License-Identifier: BSD-2-Clause-Patent
// Before registering clients, select the KGSL cache policy on the active GPU
// context. Compare independent NC and WB inner-shareable mappings of driver
// memory. An inconclusive observation retains explicit cache maintenance.
extern "C" volatile uint32_t native_adreno_io_coherent, native_adreno_owned_coherent;
static NativeAdrenoMemory padCoherenceMemory[2];
static uint32_t padCoherenceStage, padCoherenceCounts[2][3];
// SPDX-License-Identifier: BSD-2-Clause-Patent
// Compare dirty CPU lines in two pinned imports with distinct backing. The CP
// reads both through read-only PTEs and writes into the existing NC scratch page.
static NativeAdrenoMemory padReadImport[2];
static IOBufferMemoryDescriptor *padReadBacking[2];
static uint32_t padImportObserved[2];
extern "C" uint32_t opd2404_import_read_snoops;
extern "C" uint32_t opd2404_import_rw_pin_snoops;
extern "C" uint64_t opd2404_snooped_imports[3];
extern "C" uint64_t opd2404_read_clean_bytes[2];

static IOReturn padQualifyImportedReads(const NativeAdrenoRingClock &rclock, NativeAdrenoVm *vm, uint64_t base, uint64_t destination)
{
    constexpr unsigned bytes = 16384, lines = 64, stride = 16;
    uint64_t handles[2] = {};
    unsigned mapped = 0;
    bool writablePins = true;
    volatile uint32_t *source[2] = {};
    auto *result = static_cast<uint32_t *>(padCoherenceMemory[0].mapping());
    uint32_t commands[13] = {}, fence = 0, retired = 0;
    IOReturn status = kIOReturnSuccess;
    for (unsigned i = 0; i < 2; ++i) {
        auto *backing = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
            IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryPhysicallyContiguous),
            bytes, ((1ULL << 36) - 1) & ~uint64_t(bytes - 1));
        if (!backing) goto cleanup;
        padReadBacking[i] = backing;
        auto *address = static_cast<uint32_t *>(backing->getBytesNoCopy());
        if (!address || (reinterpret_cast<uintptr_t>(address) & (bytes - 1))) goto cleanup;
        if (padReadImport[i].importTask(kernel_task, reinterpret_cast<uintptr_t>(address), bytes, 36, bytes)) goto cleanup;
        writablePins &= !padReadImport[i].readOnly();
        source[i] = address;
        const uint64_t va = base + i * bytes;
        if (vm->map(&padReadImport[i], 0, va, ArmSmmu4KRead, i, i ? 3 : 2, &handles[i])) {
            if (vm->poisoned()) return kIOReturnIOError;
            goto cleanup;
        }
        ++mapped;
        if (AdrenoPM4Type7(0x75, 5, commands + i * 6) != AdrenoPM4Success) goto cleanup;
        const uint64_t dst = destination + i * 4096;
        commands[6*i+1] = 1024; commands[6*i+2] = uint32_t(va); commands[6*i+3] = va >> 32;
        commands[6*i+4] = uint32_t(dst); commands[6*i+5] = dst >> 32;
    }
    if (AdrenoPM4Type7(0x12, 0, &commands[12]) != AdrenoPM4Success) goto cleanup;
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        const uint32_t salt = 0xa7500000 + 0x10000 * attempt;
        for (unsigned i = 0; i < 2; ++i) {
            for (unsigned j = 0; j < 1024; ++j) source[i][j] = salt + j;
            if (NativeAdrenoMaintainOwnedPages(padReadBacking[i]->getBytesNoCopy(), 4096, NativeAdrenoCleanInvalidate))
                goto cleanup;
        }
        bzero(result, 8192);
        if (NativeAdrenoMaintainOwnedPages(result, 8192, NativeAdrenoCleanInvalidate)) goto cleanup;
        for (unsigned k = 0; k < lines; ++k) {
            const unsigned j = ((17 * k + attempt) % lines) * stride;
            for (auto *p : source) p[j] = p[j] + 0x2000;
        }
        __asm__ volatile("dsb sy" ::: "memory");
        status = gRing.submit(commands, 13, &fence);
        if (status) break;
        if (gRing.wait(fence, &rclock, 200000, &retired) != NativeAdrenoRingFenceComplete ||
            gRing.idle(&rclock, 200000)) return kIOReturnTimeout;
        if (NativeAdrenoMaintainOwnedPages(result, 8192, NativeAdrenoInvalidate)) goto cleanup;
        unsigned ncOld = 0, wbFresh = 0;
        for (unsigned j = 0; j < 1024; j += stride) {
            ncOld += result[j] == salt + j;
            wbFresh += result[1024+j] == salt + 0x2000 + j;
        }
        padImportObserved[0] = ncOld;
        padImportObserved[1] = wbFresh;
        if (ncOld >= 3 * lines / 4 && wbFresh == lines) break;
    }
cleanup:
    if (status && gRing.idle(&rclock, 200000)) return status;
    while (mapped) if (vm->unmap(handles[--mapped])) return kIOReturnIOError;
    for (unsigned i = 0; i < 2; ++i) {
        if (padReadImport[i].backed() && padReadImport[i].release()) return kIOReturnIOError;
        if (padReadBacking[i]) { padReadBacking[i]->release(); padReadBacking[i] = nullptr; }
    }
    if (!status && padImportObserved[0] >= 48 && padImportObserved[1] == 64) {
        if (writablePins)
            __atomic_store_n(&opd2404_import_rw_pin_snoops, 1u, __ATOMIC_RELEASE);
        __atomic_store_n(&opd2404_import_read_snoops, 1u, __ATOMIC_RELEASE);
    }
    return status;
}


static IOReturn padSelectGpuCoherence(const NativeAdrenoRingClock &rclock, NativeAdrenoVm *vm)
{
    constexpr unsigned bytes = 16384, wordsPerPage = 1024;
    constexpr unsigned wordsPerLine = 64 / sizeof(uint32_t), lines = wordsPerPage / wordsPerLine;
    constexpr uint64_t iova = 0x18000000;
    unsigned mapped = 0, allocated = 0;
    uint32_t counts[2][3] = {}, stage = 0;
    uint64_t handles[2] = {};
    volatile uint32_t *cpu[2] = {};
    uint32_t commands[25] = {}, fence = 0, retired = 0;
    unsigned cursor = 0;
    bool qualified = false;
    IOReturn status = kIOReturnSuccess;

    // Each set owns a whole native CPU page. No physical page has multiple
    // GPU cache attributes. The client aperture is still unpublished.
    for (unsigned i = 0; i < 2; ++i) {
        auto &memory = padCoherenceMemory[i];
        if (memory.allocate(bytes, 36, false, bytes)) goto cleanup;
        ++allocated;
        cpu[i] = static_cast<volatile uint32_t *>(memory.mapping());
        const uint64_t base = iova + i * bytes;
        if (vm->map(&memory, 0, base, ArmSmmu4KRead | ArmSmmu4KWrite,
                    i, i ? 3 : 2, &handles[i])) {
            if (vm->poisoned()) return kIOReturnIOError;
            goto cleanup;
        }
        ++mapped;
        for (unsigned pair = 0; pair < 2; ++pair) {
            const uint64_t src = base + 8192 * pair, dst = src + 4096;
            if (AdrenoPM4Type7(0x75, 5, &commands[cursor]) != AdrenoPM4Success) goto cleanup;
            commands[cursor + 1] = wordsPerPage;
            commands[cursor + 2] = static_cast<uint32_t>(src);
            commands[cursor + 3] = src >> 32;
            commands[cursor + 4] = static_cast<uint32_t>(dst);
            commands[cursor + 5] = dst >> 32;
            cursor += 6;
        }
    }
    if (AdrenoPM4Type7(0x12, 0, &commands[cursor]) != AdrenoPM4Success) goto cleanup;
    stage = 1;
    for (unsigned attempt = 0; attempt < 3 && !qualified; ++attempt) {
        const uint32_t salt = 0x12500000 + attempt * 0x100000;
        for (unsigned i = 0; i < 2; ++i) {
            for (unsigned j = 0; j < wordsPerPage; ++j) {
                cpu[i][j] = salt + j;
                cpu[i][1024 + j] = 0;
                cpu[i][2048 + j] = salt + 0x4000 + j;
                cpu[i][3072 + j] = 0;
            }
            if (NativeAdrenoMaintainOwnedPages(padCoherenceMemory[i].mapping(), bytes, NativeAdrenoCleanInvalidate))
                goto cleanup;
        }
        // Touch one word per 64-byte cache line in a permuted order. A full
        // streaming overwrite can reach memory even through the WB CPU view,
        // leaving the NC control with the same source value as the WB probe.
        for (unsigned line = 0; line < lines; ++line) {
            const unsigned j = ((line * 17 + attempt) % lines) * wordsPerLine;
            for (unsigned i = 0; i < 2; ++i) {
                const uint32_t old = cpu[i][j];
                cpu[i][j] = old + 0x2000;
                (void)cpu[i][3072 + j]; // warm the clean destination in the CPU cache
            }
        }
        __asm__ volatile("dsb sy" ::: "memory");
        status = gRing.submit(commands, cursor + 1, &fence);
        if (status) break;
        if (gRing.wait(fence, &rclock, 200000, &retired) != NativeAdrenoRingFenceComplete ||
            gRing.idle(&rclock, 200000)) {
            // An outstanding command may still reference these driver buffers.
            return kIOReturnTimeout;
        }
        stage = 2;
        bzero(counts, sizeof(counts));
        for (unsigned i = 0; i < 2; ++i) {
            for (unsigned j = 0; j < wordsPerPage; ++j)
                counts[i][0] += cpu[i][3072 + j] == salt + 0x4000 + j;
            auto *readback = static_cast<uint8_t *>(padCoherenceMemory[i].mapping()) + 4096;
            if (NativeAdrenoMaintainOwnedPages(readback, 4096, NativeAdrenoInvalidate)) goto cleanup;
            for (unsigned j = 0; j < wordsPerPage; j += wordsPerLine) {
                const auto value = cpu[i][1024 + j];
                counts[i][1] += value == salt + j;
                counts[i][2] += value == salt + 0x2000 + j;
            }
        }
        qualified = counts[0][0] <= wordsPerPage / 4 && counts[0][1] >= 3 * lines / 4 &&
                    counts[1][0] == wordsPerPage && counts[1][2] == lines;
    }
    if (qualified) {
        const IOReturn probed = padQualifyImportedReads(rclock,vm, iova + 2 * bytes, iova);
        if (probed) return probed;
    }
cleanup:
    if (status && gRing.idle(&rclock, 200000)) return status;
    while (mapped) {
        if (vm->unmap(handles[--mapped])) return kIOReturnIOError;
    }
    while (allocated) {
        if (padCoherenceMemory[--allocated].release()) return kIOReturnIOError;
    }
    if (qualified) {
        native_adreno_owned_coherent = 1;
        native_adreno_io_coherent = 1;
        stage = 3;
    }
    memcpy(padCoherenceCounts, counts, sizeof(counts));
    __atomic_store_n(&padCoherenceStage, stage, __ATOMIC_RELEASE);
    return status;
}

NativeAdrenoCpInit gCpInit;
NativeAdrenoSubmit *gSubmit = nullptr;
NativeAdrenoTimer gTimer;
NativeAdrenoMemory gZapMetadata;
bool gIrqAttached = false;
bool gZapDone = false;
uint32_t gPauseUs = 1000;
static unsigned gRingWaiters;
volatile uint32_t gIrqCount = 0;
uint32_t gIrqEmpty = 0;

NativeAdrenoAbiDeviceInfo gA750DeviceInfo = {
    0x43051401u,                // chip_id: Adreno 750v2 (SM8650)
    3u << 20,                   // gmem_bytes: 3 MiB
    0x1000000ULL,               // gmem_base: 16 MiB
    0x1fffffffff000ULL,         // uche_trap_base
    GpuClientVaStart,           // va_start: 0x100000000
    0,                          // va_size: filled from SMMU IAS
    16,                         // highest_bank_bit
    6,                          // ubwc_swizzle (levels 2+3)
    1,                          // macrotile_mode (8-channel)
    4,                          // ubwc_version (UBWC 4.0)
    NativeAdrenoDeviceClientIova,
    0
};

unsigned bootArg(const char *name, unsigned fallback) {
    unsigned v = fallback;
    PE_parse_boot_argn(name, &v, sizeof v);
    return v;
}

uint64_t nowUs(void *) {
    uint64_t abs = mach_absolute_time(), ns = 0;
    absolutetime_to_nanoseconds(abs, &ns);
    return ns / 1000ULL;
}

void logRow(unsigned slot, const char *text) {
    if (slot < 40) {
        size_t i = 0;
        for (; i < 51 && text[i]; ++i) native_gpu_row_log[slot][i] = text[i];
        native_gpu_row_log[slot][i] = '\0';
        if (slot + 1 > native_gpu_row_count) native_gpu_row_count = slot + 1;
    }
    IOLog("caihong-gpu: %s\n", text);
}

void setStatus(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void setStatus(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(caihong_gpu_status_line, sizeof caihong_gpu_status_line, fmt, ap);
    va_end(ap);
    IOLog("caihong-gpu: %s\n", caihong_gpu_status_line);
}

volatile uint32_t *physToMmio32(uint32_t addr) {
    if (addr >= 0x03d00000u && addr < 0x03d40000u && gVa[GPB_WIN_GPU])
        return reinterpret_cast<volatile uint32_t *>(gVa[GPB_WIN_GPU] + (addr - 0x03d00000u));
    if (addr >= 0x03d50000u && addr < 0x03d51000u && gRsccVa)
        return reinterpret_cast<volatile uint32_t *>(gRsccVa + (addr - 0x03d50000u));
    if (addr >= 0x03d69000u && addr < 0x03d91000u && gGmuVa)
        return reinterpret_cast<volatile uint32_t *>(gGmuVa + (addr - 0x03d69000u));
    if (addr >= 0x03d90000u && addr < 0x03d9a000u && gVa[GPB_WIN_GPUCC])
        return reinterpret_cast<volatile uint32_t *>(gVa[GPB_WIN_GPUCC] + (addr - 0x03d90000u));
    if (addr >= 0x03da0000u && addr < 0x03de0000u && gVa[GPB_WIN_SMMU])
        return reinterpret_cast<volatile uint32_t *>(gVa[GPB_WIN_SMMU] + (addr - 0x03da0000u));
    if (addr >= 0x0b284000u && addr < 0x0b285000u && gPdcVa)
        return reinterpret_cast<volatile uint32_t *>(gPdcVa + (addr - 0x0b284000u));
    return nullptr;
}

bool mmioRd32(uint32_t addr, uint32_t *out) {
    volatile uint32_t *p = physToMmio32(addr);
    if (!p) return false;
    *out = *p;
    __asm__ volatile("dsb ld" ::: "memory");
    return true;
}

bool mmioWr32(uint32_t addr, uint32_t val) {
    volatile uint32_t *p = physToMmio32(addr);
    if (!p) return false;
    *p = val;
    __asm__ volatile("dsb sy" ::: "memory");
    return true;
}

bool mmioWr64(uint32_t addr, uint64_t val) {
    volatile uint32_t *p = physToMmio32(addr);
    if (!p || (addr & 7u)) return false;
    *static_cast<volatile uint64_t *>(static_cast<volatile void *>(p)) = val;
    __asm__ volatile("dsb sy" ::: "memory");
    return true;
}

uint32_t gpuRd(uint32_t dwordReg) {
    uint32_t v = 0;
    mmioRd32(0x03d00000u + dwordReg * 4u, &v);
    return v;
}

void gpuWr(uint32_t dwordReg, uint32_t val) {
    mmioWr32(0x03d00000u + dwordReg * 4u, val);
}

void gpuWr64(uint32_t dwordReg, uint64_t val) {
    gpuWr(dwordReg, uint32_t(val));
    gpuWr(dwordReg + 1u, uint32_t(val >> 32));
}

// GPB callbacks
int gpbRd(void *, unsigned w, uint32_t off, uint32_t *out) {
    if (w >= 5 || !gVa[w]) return -1;
    *out = *reinterpret_cast<volatile uint32_t *>(gVa[w] + off);
    __asm__ volatile("dsb ld" ::: "memory");
    return 0;
}

int gpbWr(void *, unsigned w, uint32_t off, uint32_t val) {
    if (w >= 5 || !gVa[w]) return -1;
    *reinterpret_cast<volatile uint32_t *>(gVa[w] + off) = val;
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}

void gpbDelay(void *, unsigned us) { IODelay(us); }

// Ring / Timer callbacks
static void padNotifyGpuSubmit();
int ringWrite(void *, uint32_t reg, uint32_t val) {
    if (!mmioWr32(0x03d00000u+reg*4u,val)) return 1;
    if (reg==0x0807u) padNotifyGpuSubmit();
    return 0;
}
int ringRead(void *, uint32_t reg, uint32_t *val) { return mmioRd32(0x03d00000u + reg * 4u, val) ? 0 : 1; }
int ringBarrier(void *) { __asm__ volatile("dsb sy" ::: "memory"); return 0; }
int ringPublish(void *, const volatile uint32_t *, size_t) { __asm__ volatile("dsb sy" ::: "memory"); return 0; }
int ringAcquire(void *, volatile uint32_t *, size_t) { __asm__ volatile("dsb sy" ::: "memory"); return 0; }
int ringIdle(void *) {
    if (gIrqAttached && ml_get_interrupts_enabled() && !ml_at_interrupt_context() && get_preemption_level() == 0) {
        // Publish the waiter before arming. An interrupt in the gap is
        // covered by the sequence recheck, even if there was no waiter yet.
        const auto seq=__atomic_load_n(&gIrqCount,__ATOMIC_SEQ_CST);
        __atomic_add_fetch(&gRingWaiters, 1u, __ATOMIC_SEQ_CST);
        if (assert_wait_timeout(reinterpret_cast<event_t>(const_cast<uint32_t *>(&gIrqCount)),
                                THREAD_UNINT, gPauseUs, NSEC_PER_USEC) == THREAD_WAITING) {
            if (__atomic_load_n(&gIrqCount,__ATOMIC_SEQ_CST)!=seq) {
                // The IRQ may already have pulled us from the wait queue.
                // Only skip the block after we know our own wait is gone.
                const auto result = clear_wait(current_thread(),THREAD_AWAKENED);
                if (result != KERN_SUCCESS && result != KERN_NOT_WAITING)
                    thread_block(THREAD_CONTINUE_NULL);
            } else {
                thread_block(THREAD_CONTINUE_NULL);
            }
        }
        __atomic_sub_fetch(&gRingWaiters, 1u, __ATOMIC_SEQ_CST);
        return 0;
    }
    IODelay(20);
    return 0;
}
int timerRead(void *, uint32_t reg, uint32_t *val) { return mmioRd32(0x03d00000u + reg * 4u, val) ? 0 : 1; }

// HFI queue barrier
void hfiBarrier(void *) { __asm__ volatile("dsb sy" ::: "memory"); }

static unsigned caiCounterMode;
static ggh_io caiGovernorHfi;
// Allocated before publishing the restart callback, immutable thereafter.
// Serialize bounded counter MMIO and governor HFI enqueue with restart.
// Never hold across an ACK poll, wait, log or the reset sequence itself.
static IOSimpleLock *padCounterLock;
static void padStopCounters()
{
    const auto flags = padCounterLock ? IOSimpleLockLockDisableInterrupt(padCounterLock) : 0;
    __atomic_store_n(&caiCounterMode,0u,__ATOMIC_RELEASE);
    if (padCounterLock) IOSimpleLockUnlockEnableInterrupt(padCounterLock,flags);
}
static bool padCountersReady()
{
    return padCounterLock && __atomic_load_n(&caiCounterMode,__ATOMIC_ACQUIRE)==2u;
}
// Send one HFI message on queue 0, ring doorbell, wait for ACK on queue 1.
int hfiExchange(struct ggh_io *q, uint32_t id, const uint32_t *payload, uint32_t words,
                bool query, bool legacy, uint32_t *outVal) {
    uint32_t req[164];
    if (words > 160) return -1;
    const uint32_t seq = (gHfiSeq++) & 0xfffu;
    const uint32_t hdr = (seq << 20) | ((words + 1u) << 8) | (id & 0xffu);
    req[0] = hdr;
    for (uint32_t i = 0; i < words; ++i) req[i + 1] = payload[i];
    const bool governor = q == &caiGovernorHfi;
    if (governor && !padCountersReady()) return -8;
    const auto flags = governor ? IOSimpleLockLockDisableInterrupt(padCounterLock) : 0;
    int posted = 0;
    if (governor && !padCountersReady()) posted = -8;
    else if (ggh_send(q, req, words + 1u) != GGH_OK) posted = -2;
    else if (!mmioWr32(0x03d7e650u, 1u)) posted = -3; // HFI doorbell
    if (governor) IOSimpleLockUnlockEnableInterrupt(padCounterLock,flags);
    if (posted) return posted;

    uint32_t reply[255];
    for (unsigned poll = 0; poll < 20000; ++poll) {
        if (governor && !padCountersReady()) return -8;
        for (unsigned qi = 1; qi <= 2; ++qi) {
            unsigned n = 0;
            int st = ggh_receive(q, qi, reply, 255, &n);
            if (st == GGH_EMPTY) continue;
            if (st != GGH_OK || !n) return -4;
            if (qi == 2) continue; // debug queue, drain
            uint32_t rh = reply[0];
            if (((rh >> 16) & 0xfu) != 1u) continue; // not an ACK
            if (n<3) return -5;
            const uint32_t allowed = query ? (1u<<19) : 0u;
            if ((rh & 0xffu)!=(id & 0xffu) || ((reply[1]^hdr)&~allowed)) continue;
            if (n < 4 && !(legacy && n == 3)) return -5;
            uint32_t val = reply[2];
            uint32_t status = (n >= 4) ? reply[3] : 0;
            if (outVal) *outVal = val;
            if (status != 0 || (!query && val != 0)) return -6;
            return 0;
        }
        if (native_gpu_dcvs[0] && poll>=20) {
            if (poll>=220) break;
            IOSleep(1);
        } else IODelay(10);
    }
    return -7; // timeout
}

// SM8650 RSC/PDC init sequence (from nian-houji GpuStockGmu.h, verified on SM8650)
struct RegWrite { uint32_t addr, val; };
static const RegWrite kSm8650Rsc[] = {
    {0x0b284520u, 0u},
    {0x0b284500u, 0x80000001u},
    {0x03d50010u, 1u << 24},
    {0x03d5002cu, 1u},
    {0x03d50038u, 0u}, {0x03d50034u, 0u},
    {0x03d50040u, 0u}, {0x03d5003cu, 0u},
    {0x03d50048u, 0x80000021u}, {0x03d50044u, 0u},
    {0x03d50400u, 0u},
    {0x03d50020u, 0x4520u},
    {0x03d50024u, 0x4510u},
    {0x03d50028u, 0x4514u},
    {0x03d50550u, 0xeaaae5a0u},
    {0x03d50554u, 0xe1a1ebabu},
    {0x03d50558u, 0xa2e0a581u},
    {0x03d5055cu, 0xecac82e2u},
    {0x03d50560u, 0x0020edadu},
};

static const RegWrite kSm8650GmuBoot[] = {
    {0x03d7e3c4u, 1u},
    {0x03d7e3c0u, 1u},
    {0x03d7e070u, 0u},
    {0x03d7e004u, 2u},
    {0x03d7e614u, GGH_IOVA},
    {0x03d7e610u, 1u},
    {0x03d8ec44u, 0x80c808a0u},
    {0x03d7e0b4u, 0x4052u},
    {0x03d0f114u, 0u},
    {0x03d7e740u, GGH_VRB_IOVA},
    {0x03d7e738u, 0u},
    {0x03d7e73cu, 0x07090100u}, // gen7_9_1
    {0x03d7e734u, GGH_LOG_IOVA | 15u},
    {0x03d7d03cu, 1u},
    {0x03d7d000u, 1u},
    {0x03d7d004u, 1u},
    {0x03d7e64cu, 0xffffffffu},
    {0x03d8ec18u, 0xffffffffu},
    {0x03d7e618u, 0u},
};

// Map a single physical MMIO range non-cacheable.
OSSharedPtr<IOMemoryMap> mapMmio(uint64_t phys, uint64_t len, volatile uint8_t **vaOut) {
    IODeviceMemory *m = IODeviceMemory::withRange(phys, len);
    if (!m) return nullptr;
    OSSharedPtr<IOMemoryMap> map(m->map(kIOMapAnywhere | kIOMapInhibitCache), OSNoRetain);
    m->release();
    if (map && vaOut) *vaOut = reinterpret_cast<volatile uint8_t *>(map->getVirtualAddress());
    return map;
}

struct ScmRes { int64_t a0; uint64_t a1; };
ScmRes scmCall(uint64_t fn, uint64_t arginfo, uint64_t p0, uint64_t p1, uint64_t p2, uint64_t p3 = 0);

int gAopAcdRc = 0;

// Send "{class: gpu, res: acd, val: 0}" to AOP over APSS QMP MSGRAM (0x0c300000) + IPCC (0x0040600c).
int sendAopAcdDisable() {
    volatile uint8_t *msgVa = nullptr, *ipccVa = nullptr;
    OSSharedPtr<IOMemoryMap> msgMap = mapMmio(0x0c300000ULL, 0x1000, &msgVa);
    OSSharedPtr<IOMemoryMap> ipccMap = mapMmio(0x00406000ULL, 0x1000, &ipccVa);
    if (!msgMap || !ipccMap || !msgVa || !ipccVa) return -1;
    auto rd = [&](uint32_t off) -> uint32_t {
        uint32_t v = *reinterpret_cast<volatile uint32_t *>(msgVa + off);
        __asm__ volatile("dsb ld" ::: "memory");
        return v;
    };
    auto wr = [&](uint32_t off, uint32_t v) {
        *reinterpret_cast<volatile uint32_t *>(msgVa + off) = v;
        __asm__ volatile("dsb sy" ::: "memory");
    };
    auto kick = [&]() {
        *reinterpret_cast<volatile uint32_t *>(ipccVa + 0x0cu) = 0u;
        __asm__ volatile("dsb sy" ::: "memory");
    };
    if (rd(0x00u) != 0x4d41494cu || rd(0x04u) != 1u) return -2;
    if (rd(0x0cu) != 0x0000ffffu || rd(0x10u) != 0x0000ffffu ||
        rd(0x24u) != 0x0000ffffu || rd(0x28u) != 0x0000ffffu) return -3;
    if (rd(0x2cu) != 0xffff0000u || rd(0x30u) != 0xffff0000u) return -4;
    const uint32_t sz = rd(0x34u), off = rd(0x38u);
    if (sz < 36u || off < 0x40u || off + sz > 0x400u || (off & 3u) || rd(off) != 0u) return -5;
    wr(0x2cu, 0x0000ffffu);
    kick();
    bool opened = false;
    for (unsigned p = 0; p < 5000; ++p) {
        if (rd(0x14u) == 0x0000ffffu && rd(0x18u) != 0x0000ffffu) {
            wr(0x18u, 0x0000ffffu);
            kick();
        }
        if (rd(0x30u) == 0x0000ffffu && rd(0x14u) == 0x0000ffffu) { opened = true; break; }
        IODelay(10);
    }
    if (!opened) return -6;
    static const uint32_t kMsg[8] = {
        0x616c637bu, 0x203a7373u, 0x2c757067u, 0x73657220u,
        0x6361203au, 0x76202c64u, 0x203a6c61u, 0x00007d30u,
    };
    for (unsigned i = 0; i < 8; ++i) wr(off + 4u + i * 4u, kMsg[i]);
    wr(off, 32u);
    kick();
    bool sent = false;
    for (unsigned p = 0; p < 10000; ++p) {
        if (rd(off) == 0u) { sent = true; break; }
        IODelay(10);
    }
    wr(0x2cu, 0xffff0000u);
    kick();
    for (unsigned p = 0; p < 5000; ++p) {
        if (rd(0x30u) == 0xffff0000u) break;
        IODelay(10);
    }
    return sent ? 0 : -7;
}

// Build GMU SMMU bank 2 page tables, program bank 2 + SMR0 (SID 5), cold-start GMU, run HFI Host Profile.
static bool caiStockTables;
static unsigned caiStockLevels;
static AdrenoHfiStartupStatus padA750HfiVotes(AdrenoHfiStartupConfig &config, ShengGmuDbStatus &dbStatus)
{
    const auto map = mapMmio(SHENG_GMU_COMMAND_DB_BASE, SHENG_GMU_COMMAND_DB_BYTES,nullptr);
    auto *copy = map ? static_cast<uint8_t *>(IOMallocData(SHENG_GMU_COMMAND_DB_BYTES)) : nullptr;
    if (!copy)
        return AdrenoHfiStartupInvalid;
    for (size_t offset = 0; offset < SHENG_GMU_COMMAND_DB_BYTES; offset += sizeof(uint32_t)) {
        const uint32_t value = *reinterpret_cast<const volatile uint32_t *>(map->getVirtualAddress()+offset);
        memcpy(copy + offset, &value, sizeof(value));
    }
    ShengGmuVoteInputs votes{};
    votes.chip_id = gA750DeviceInfo.chip_id;
    // Board AOP DB version from the bound OPD2404 cold-boot receipt.
    dbStatus = ShengGmuCommandDbInputs(copy, SHENG_GMU_COMMAND_DB_BYTES, 1, &votes);
    const auto status = dbStatus == ShengGmuDbSuccess ? ShengGmuBuildStartup(&votes, &config) : AdrenoHfiStartupInvalid;
    IOFreeData(copy, SHENG_GMU_COMMAND_DB_BYTES);
    return status;
}


// Return 1 only before sending anything. After an HFI transfer has started,
// never switch table formats on the same live firmware session.
static int caiPerformanceTables(ggh_io *hfi) {
    unsigned stock=0;
    PE_get_default("opd2404-gpu-stock-dvfs",&stock,sizeof(stock));
    if (stock!=1 || !bootArg("gpu-stock",1)) return 1;
    uint32_t version=0;
    AdrenoHfiStartupConfig config{};
    ShengGmuDbStatus db=ShengGmuDbArgument;
    if (!mmioRd32(0x03d74ff0u,&version) || version!=0x20060001 ||
        padA750HfiVotes(config,db)!=AdrenoHfiStartupSuccess ||
        config.gpu_count!=sizeof(padGpuMHz)/sizeof(padGpuMHz[0]) ||
        config.gmu_count!=3 || config.bandwidth_count!=sizeof(padGpuDdrKbps)/sizeof(padGpuDdrKbps[0])) {
        IOLog("cai-hfi: legacy fw=%x db=%u gx=%u gmu=%u bw=%u\n",version,unsigned(db),
              config.gpu_count,config.gmu_count,config.bandwidth_count);
        return 1;
    }
    uint32_t bw[159]{},id=0; size_t bwSize=0;
    if (AdrenoHfiStartupEncode(&config,AdrenoHfiStageBandwidth,&id,bw,159,&bwSize) ||
        id!=3 || bwSize!=159) return 1;
    uint32_t payload[159]{};
    size_t size = 0;
    payload[size++] = 0;
    payload[size++] = 1; // HFI_TABLE_GPU_PERF
    payload[size++] = config.gpu_count;
    payload[size++] = 3;
    for (unsigned i = 0; i < config.gpu_count; ++i) {
        payload[size++] = config.gpu[i].vote;
        payload[size++] = UINT32_MAX;
        payload[size++] = static_cast<uint32_t>(config.gpu[i].hz / 1000);
    }
    payload[size++] = config.gmu_count;
    payload[size++] = 2;
    for (unsigned i = 0; i < config.gmu_count; ++i) {
        payload[size++] = config.gmu[i].vote;
        payload[size++] = static_cast<uint32_t>(config.gmu[i].hz / 1000);
    }

    if (size!=6u+3u*config.gpu_count+2u*config.gmu_count) return 1;
    const int perfRc=hfiExchange(hfi,15,payload,unsigned(size),false,true,nullptr);
    const int bwRc=perfRc ? -1 : hfiExchange(hfi,id,bw,unsigned(bwSize),false,true,nullptr);
    IOLog("cai-hfi: fw=%x db=%u gx=%u gmu=%u bw=%u perf_rc=%d bw_rc=%d\n",version,unsigned(db),
          config.gpu_count,config.gmu_count,config.bandwidth_count,perfRc,bwRc);
    if (perfRc || bwRc) return perfRc ? -13 : -14;
    caiStockLevels=config.gpu_count;
    caiStockTables=true;
    return 0;
}
int sm8650GmuColdStart(uint32_t smmuId0, uint32_t smmuId2, struct ggh_io *hfiOut) {
    const uint8_t *fw = &native_adreno_firmware_image_size ? native_adreno_firmware_image : nullptr;
    const size_t fwBytes = fw ? static_cast<size_t>(native_adreno_firmware_image_size) : 0;
    if (!fw || fwBytes < 1024) { logRow(2, "GMU no firmware image"); return -1; }

    struct gg_fw_block blocks[GG_FW_MAX_BLOCKS];
    struct gg_reservation resv[GG_FW_MAX_BLOCKS];
    size_t nb = 0, nr = 0;
    if (gg_fw_plan(fw, fwBytes, blocks, GG_FW_MAX_BLOCKS, &nb) != GG_FW_OK) {
        logRow(2, "GMU gg_fw_plan failed");
        return -2;
    }
    if (gg_memory_plan(blocks, nb, resv, GG_FW_MAX_BLOCKS, &nr) != GG_FW_OK || nr + 3 > kGmuMaxAllocs) {
        logRow(2, "GMU gg_memory_plan failed");
        return -3;
    }

    // Allocate 5 firmware reservations + HFI + LOG + VRB (36-bit physical, contiguous, WC CPU map).
    gGmuAllocCount = static_cast<unsigned>(nr + 3);
    gHfiAllocIdx = static_cast<int>(nr);
    ArmSmmu4KRange ranges[kGmuMaxAllocs] = {};
    for (unsigned i = 0; i < gGmuAllocCount; ++i) {
        uint32_t iova = 0, bytes = 0;
        uint32_t perms = ArmSmmu4KRead | ArmSmmu4KWrite | ArmSmmu4KPrivileged;
        unsigned writeback = (i < nr) ? 1u : 0u;
        if (i < nr) {
            iova = resv[i].iova;
            bytes = resv[i].bytes;
            if (resv[i].region == GG_ICACHE) perms |= ArmSmmu4KExecute;
        } else if (i == nr) {
            iova = GGH_IOVA; bytes = GGH_BYTES;
        } else if (i == nr + 1) {
            iova = GGH_LOG_IOVA; bytes = GGH_LOG_BYTES;
        } else {
            iova = GGH_VRB_IOVA; bytes = GGH_VRB_BYTES;
        }
        const IOReturn ar = gGmuAllocs[i].allocate(bytes, 36, true, bytes);
        if (ar != kIOReturnSuccess || gGmuAllocs[i].spanCount() != 1) {
            char msg[80];
            snprintf(msg, sizeof msg, "GMU alloc i=%u iova=%x bytes=%x st=%x spans=%u",
                     i, iova, bytes, unsigned(ar), unsigned(gGmuAllocs[i].spanCount()));
            logRow(2, msg);
            return -4;
        }
        const uint64_t pa = gGmuAllocs[i].spans()[0].physical;
        gGmuAllocPhys[i] = pa;
        gGmuAllocIova[i] = iova;
        gGmuAllocBytes[i] = bytes;
        if (i < nr) {
            // Firmware reservations (WB for GMU): write via kernel WB mapping and publish to PoC (no WB/WC alias mismatch).
            gGmuAllocVa[i] = reinterpret_cast<volatile uint8_t *>(gGmuAllocs[i].mapping());
            memset(gGmuAllocs[i].mapping(), 0, bytes);
        } else {
            // HFI / LOG / VRB (NC for GMU): clean+invalidate WB alias, then map WC for lock-free polling.
            gGmuAllocs[i].publishForDevice(0, bytes, true);
            IODeviceMemory *m = IODeviceMemory::withRange(pa, bytes);
            if (m) {
                gGmuAllocMaps[i] = OSSharedPtr<IOMemoryMap>(m->map(kIOMapAnywhere | kIOMapWriteCombineCache), OSNoRetain);
                m->release();
            }
            if (!gGmuAllocMaps[i]) { logRow(2, "GMU wc map failed"); return -5; }
            gGmuAllocVa[i] = reinterpret_cast<volatile uint8_t *>(gGmuAllocMaps[i]->getVirtualAddress());
            for (uint32_t b = 0; b < bytes; ++b) gGmuAllocVa[i][b] = 0;
        }
        ranges[i] = ArmSmmu4KRange{iova, pa, bytes, perms, writeback, 3};
    }

    // Copy non-TCM firmware blocks into their reservations, then clean+invalidate to PoC for GMU.
    for (size_t bi = 0; bi < nb; ++bi) {
        const auto &b = blocks[bi];
        if (!b.size || b.region == GG_ITCM || b.region == GG_DTCM) continue;
        bool placed = false;
        for (unsigned i = 0; i < nr; ++i) {
            if (b.address >= gGmuAllocIova[i] &&
                uint64_t(b.address - gGmuAllocIova[i]) + b.size <= gGmuAllocBytes[i]) {
                uint8_t *dst = static_cast<uint8_t *>(gGmuAllocs[i].mapping()) + (b.address - gGmuAllocIova[i]);
                memcpy(dst, fw + b.payload_offset, b.size);
                placed = true;
                break;
            }
        }
        if (!placed) { logRow(2, "GMU block unplaced"); return -6; }
    }
    for (unsigned i = 0; i < nr; ++i) gGmuAllocs[i].publishForDevice(0, gGmuAllocBytes[i], true);

    // Initialize 17-queue HFI ring in GGH_IOVA buffer.
    if (ggh_init(const_cast<uint8_t *>(gGmuAllocVa[gHfiAllocIdx]), GGH_BYTES, GGH_IOVA) != GGH_OK) {
        logRow(2, "GMU ggh_init failed");
        return -7;
    }
    *hfiOut = ggh_io{
        reinterpret_cast<volatile uint32_t *>(gGmuAllocVa[gHfiAllocIdx]),
        GGH_BYTES, GGH_IOVA, nullptr, hfiBarrier
    };
    __asm__ volatile("dsb sy" ::: "memory");

    // Sort ranges by ascending IOVA as required by ArmSmmu4KBuild.
    for (unsigned i = 0; i < gGmuAllocCount; ++i) {
        for (unsigned j = i + 1; j < gGmuAllocCount; ++j) {
            if (ranges[j].iova < ranges[i].iova) {
                ArmSmmu4KRange tmp = ranges[i];
                ranges[i] = ranges[j];
                ranges[j] = tmp;
            }
        }
    }

    // Allocate 12 contiguous 4K table pages + 1 zero page (36-bit PA).
    if (gGmuTables.allocate(12 * 4096, 36, true, 12 * 4096) != kIOReturnSuccess ||
        gGmuZeroPage.allocate(4096, 36, true, 4096) != kIOReturnSuccess) {
        logRow(2, "GMU table/zero alloc failed");
        return -8;
    }
    memset(gGmuTables.mapping(), 0, 12 * 4096);
    memset(gGmuZeroPage.mapping(), 0, 4096);

    ArmSmmu4KConfig cfg = {};
    cfg.input_bits = 32;
    cfg.output_bits = 36;
    cfg.table_physical = gGmuTables.spans()[0].physical;
    cfg.leaf_budget = 2048;

    ArmSmmu4KResult built = {};
    if (ArmSmmu4KBuild(&cfg, ranges, gGmuAllocCount,
                       static_cast<uint64_t *>(gGmuTables.mapping()), 12, &built) != ArmSmmu4KSuccess) {
        logRow(2, "GMU ArmSmmu4KBuild failed");
        return -9;
    }
    gGmuTables.publishForDevice(0, 12 * 4096, true);
    gGmuZeroPage.publishForDevice(0, 4096, true);

    ArmSmmu4KContextConfig ccfg = {};
    ccfg.lower = &cfg;
    ccfg.lower_tables = &built;
    ccfg.id0 = smmuId0;
    ccfg.id2 = smmuId2;
    ccfg.asid = 1;
    ccfg.coherent_walk = 0;
    ArmSmmu4KContextImage img = {};
    const ArmSmmu4KStatus encSt = ArmSmmu4KEncodeContext(&ccfg, &img);
    if (encSt != ArmSmmu4KSuccess) {
        char msg[52];
        snprintf(msg, sizeof msg, "GMU EncCtx st=%d id0=%x id2=%x", int(encSt), smmuId0, smmuId2);
        logRow(2, msg);
        return -10;
    }

    // Step 0: Ensure CM3 is held in reset (0x3d7e000 == 1) and run SM8650 secure-CX SCM init (0x42002801).
    uint32_t cm3Rst = 0;
    mmioRd32(0x03d7e000u, &cm3Rst);
    if (cm3Rst != 1u) {
        mmioWr32(0x03d7e000u, 1u);
        IODelay(10);
    }
    int64_t scmInitA0 = -999;
    {
        const ScmRes avail = scmCall(0x42000601ULL, 1u, 0x02002801ULL, 0, 0, 0);
        if (avail.a0 == 0 && avail.a1 != 0) {
            const ScmRes init = scmCall(0x42002801ULL, 1u, 0x0bULL, 0, 0, 0); // GGS_INIT_REQUEST = ALWAYS|BCL|TSENSE
            scmInitA0 = init.a0;
        }
    }

    // Step A: RSC + PDC init.
    for (const auto &w : kSm8650Rsc) mmioWr32(w.addr, w.val);

    // Step B: Load ITCM (0x3d6d000) & DTCM (0x3d71000) and verify DTCM version marker.
    for (size_t bi = 0; bi < nb; ++bi) {
        const auto &b = blocks[bi];
        if (!b.size || (b.region != GG_ITCM && b.region != GG_DTCM)) continue;
        const uint32_t base = (b.region == GG_ITCM) ? (0x03d6d000u + b.address)
                                                    : (0x03d71000u + (b.address - 0x10004000u));
        for (uint32_t off = 0; off < b.size; off += 4) {
            const uint32_t word = gg_le32(fw + b.payload_offset + off);
            mmioWr32(base + off, word);
        }
    }
    uint32_t tcmVer = 0;
    mmioRd32(0x03d74ff0u, &tcmVer);

    // Step C: GMU boot registers + sample GMU AO counter.
    for (const auto &w : kSm8650GmuBoot) mmioWr32(w.addr, w.val);
    uint32_t cnt0 = 0, cnt1 = 0;
    mmioRd32(0x03d7e200u, &cnt0);
    IODelay(50);
    mmioRd32(0x03d7e200u, &cnt1);

    // Step D: Program SMMU Context Bank 2 + zero-page + ACTLR 0x32b + SMR0 (SID 5).
    {
        uint32_t scr0 = 0;
        mmioRd32(0x03da0000u, &scr0);
        if (scr0 & 1u) {
            uint32_t next = (scr0 & ~1u) | 0x406u;
            if (smmuId0 & (1u << 8)) next |= (1u << 3);
            mmioWr32(0x03da0000u, next);
        }
    }
    const uint32_t cbBase = 0x03dc0000u + 0x1000u * kGmuBank;
    mmioWr32(cbBase + 0x00u, 0u); // Disable CB2 before programming
    mmioWr32(0x03da1800u + 4u * kGmuBank, img.cba2r);
    mmioWr32(0x03da1000u + 4u * kGmuBank, img.cbar);
    mmioWr32(cbBase + 0x10u, img.tcr2);
    mmioWr32(cbBase + 0x30u, img.tcr);
    mmioWr64(cbBase + 0x20u, img.ttbr0);
    mmioWr64(cbBase + 0x28u, img.ttbr1);
    mmioWr32(cbBase + 0x38u, img.mair0);
    mmioWr32(cbBase + 0x3cu, img.mair1);
    mmioWr32(cbBase + 0x58u, 0xffffffffu); // Clear stale CB2 FSR
    const uint64_t zeroPa = gGmuZeroPage.spans()[0].physical;
    mmioWr32(0x03da6008u, uint32_t(zeroPa));
    mmioWr32(0x03da600cu, uint32_t(zeroPa >> 32));
    mmioWr32(cbBase + 0x04u, 0x32bu); // ACTLR
    mmioWr32(cbBase + 0x618u, 0u);    // TLBIALL
    mmioWr32(cbBase + 0x7f0u, 0xffffffffu); // TLBSYNC
    for (unsigned p = 0; p < 1000; ++p) {
        uint32_t st = 0;
        mmioRd32(cbBase + 0x7f4u, &st);
        if (!(st & 1u)) break;
        IODelay(1);
    }
    // Clear all SMR/S2CR slots (1..23) to invalid/FAULT before binding slot 0 -> SID 5 -> CB2.
    for (unsigned s = 1; s < 24; ++s) {
        mmioWr32(0x03da0800u + 4u * s, 0u);
        mmioWr32(0x03da0c00u + 4u * s, 0x20000u);
    }
    mmioWr32(cbBase + 0x00u, 0x1027u); // SCTLR: M | CFIE | CFRE | CFCFG | SHCFG
    mmioWr32(0x03da0c00u, kGmuBank);   // S2CR[0] -> CB2
    mmioWr32(0x03da0800u, 0x80000000u | kGmuSid); // SMR[0] VALID | SID 5

    // Step E: Release CM3 reset (0x3d7e000 = 0) and poll FW_INIT_RESULT (0x3d7e070 & 0x1ff == 0x100).
    native_gpu_power_stage = 0x72;
    mmioWr32(0x03d7e000u, 0u);
    uint32_t fwSt = 0;
    bool fwReady = false;
    for (unsigned p = 0; p < 30000; ++p) {
        mmioRd32(0x03d7e070u, &fwSt);
        if ((fwSt & 0x1ffu) == 0x100u) { fwReady = true; break; }
        IODelay(10);
    }
    if (!fwReady) {
        uint32_t fsr = 0, gfsr = 0, rstNow = 0, cbSctlr = 0, smr0 = 0, rscSt = 0;
        uint32_t cxGmu = 0, cxo = 0, hubCx = 0, memnoc = 0;
        mmioRd32(cbBase + 0x58u, &fsr);
        mmioRd32(0x03da0048u, &gfsr);
        mmioRd32(0x03d7e000u, &rstNow);
        mmioRd32(cbBase + 0x00u, &cbSctlr);
        mmioRd32(0x03da0800u, &smr0);
        mmioRd32(0x03d50404u, &rscSt);
        mmioRd32(0x03d9913cu, &cxGmu);
        mmioRd32(0x03d99144u, &cxo);
        mmioRd32(0x03d99148u, &hubCx);
        gpbRd(nullptr, GPB_WIN_GCC_GPU, GPB_GCC_GPU_MEMNOC_GFX, &memnoc);
        char msg[52];
        snprintf(msg, sizeof msg, "fw=%x rst=%x cb=%x smr=%x q=%d", fwSt, rstNow, cbSctlr, smr0, gAopAcdRc);
        logRow(3, msg);
        snprintf(msg, sizeof msg, "fsr=%x gf=%x s=%lld tv=%x", fsr, gfsr, (long long)scmInitA0, tcmVer);
        logRow(4, msg);
        snprintf(msg, sizeof msg, "pa=%llx/%llx rsc=%x", (unsigned long long)gGmuTables.spans()[0].physical,
                 (unsigned long long)gGmuAllocPhys[0], rscSt);
        logRow(5, msg);
        snprintf(msg, sizeof msg, "ck g=%x c=%x h=%x m=%x", cxGmu, cxo, hubCx, memnoc);
        logRow(6, msg);
        return -11;
    }

    // Step F: Start HFI (0x3d7e618 = 1) and poll HFI ready (0x3d7e600 & 1 == 1).
    mmioWr32(0x03d7e618u, 1u);
    uint32_t hfiSt = 0;
    bool hfiReady = false;
    for (unsigned p = 0; p < 10000; ++p) {
        mmioRd32(0x03d7e600u, &hfiSt);
        if (hfiSt & 1u) { hfiReady = true; break; }
        IODelay(10);
    }
    if (!hfiReady) { logRow(3, "GMU HFI ready timeout"); return -12; }

    int rc=caiPerformanceTables(hfiOut);
    if (rc<0) return rc;
    if (rc>0) {
        // Step G: Send SM8650 HFI Host Profile (perf table id=4, bw table id=3, core id=14, start id=10, query id=12).
        // Full SM8650 Adreno 750 GX OPP table (vlvl/mx/idx from SM8650 AOP gfx.lvl/mx.lvl + caihong.dtb):
        //   0: off, 1: 231 MHz, 2: 366 MHz, 3: 500 MHz, 4: 629 MHz, 5: 680 MHz, 6: 770 MHz (NOM), 7: 834 MHz (NOM_L1)
        static const struct { uint32_t vote, freqKhz; } kSm8650GxOpps[8] = {
            {0x00000000u, 0u},
            {0x00340201u, 231000u},
            {0x003c0203u, 366000u},
            {0x00500305u, 500000u},
            {0x00900407u, 629000u},
            {0x00c00408u, 680000u},
            {0x0100050au, 770000u},
            {0x0140060bu, 834000u},
        };
        uint32_t perf[58] = {};
        perf[0] = 8u; perf[1] = 3u;
        for (unsigned i = 0; i < 8; ++i) {
            perf[2 + i * 3 + 0] = kSm8650GxOpps[i].vote;
            perf[2 + i * 3 + 1] = 0xffffffffu; // ACD disabled
            perf[2 + i * 3 + 2] = kSm8650GxOpps[i].freqKhz;
        }
        for (unsigned i = 0; i < 6; ++i) perf[50 + i] = hhb_perf[12 + i];

        rc=0;
        if ((rc = hfiExchange(hfiOut, 4, perf, 58, false, true, nullptr)) != 0) {
            char msg[80]; snprintf(msg, sizeof msg, "HFI perf err=%d", rc); logRow(3, msg); return -13;
        }
        if ((rc = hfiExchange(hfiOut, 3, hhb_bw, 159, false, true, nullptr)) != 0) {
            char msg[80]; snprintf(msg, sizeof msg, "HFI bw err=%d", rc); logRow(3, msg); return -14;
        }
    }
    const uint32_t corePayload[1] = {0};
    if ((rc = hfiExchange(hfiOut, 14, corePayload, 1, false, true, nullptr)) != 0) {
        char msg[80]; snprintf(msg, sizeof msg, "HFI core err=%d", rc); logRow(3, msg); return -15;
    }
    if ((rc = hfiExchange(hfiOut, 10, nullptr, 0, false, true, nullptr)) != 0) {
        char msg[80]; snprintf(msg, sizeof msg, "HFI start err=%d", rc); logRow(3, msg); return -16;
    }
    const uint32_t queryPayload[2] = {125, 0};
    uint32_t qval = 0;
    if ((rc = hfiExchange(hfiOut, 12, queryPayload, 2, true, false, &qval)) != 0) {
        char msg[80]; snprintf(msg, sizeof msg, "HFI query err=%d", rc); logRow(3, msg); return -17;
    }
    char okMsg[80];
    snprintf(okMsg, sizeof okMsg, "GMU+HFI ok fw=%x hfi=%x q=%u", fwSt, hfiSt, qval);
    logRow(3, okMsg);
    return 0;
}

// Vote GX perf/bw level and assert OOB GPU_SET until GX is powered on.
static unsigned caiGxRequested, caiBwRequested, caiGxAck, caiBwAck;
static int caiGxFirstRc;
int sm8650GxOn(struct ggh_io *hfi) {
    // Clear stale GMU2HOST interrupts and unmask host notify before HFI vote + OOB GPU_SET.
    mmioWr32(0x03d7e644u, ~0u);
    mmioWr32(0x03d7e64cu, ~(1u << 23));
    unsigned perf = bootArg("gpu-perf", 6); // Default level 6 = 770 MHz (NOM)
    unsigned bw = bootArg("gpu-bw", 9);     // Default level 9 = 16.5 GB/s full DDR BW
    if (perf < 1u) perf = 1u;
    if (perf > 7u) perf = 7u;
    if (bw > 9u) bw = 9u;
    if (caiStockTables) {
        perf=ShengGmuPerfVote(1,&bw);
        if (perf!=1 || !bw) return -1;
    }
    const uint32_t vote[3] = {1u, perf, bw};
    int rc = hfiExchange(hfi, 30, vote, 3, false, true, nullptr);
    caiGxRequested=perf; caiBwRequested=bw; caiGxFirstRc=rc;
    if (rc != 0 && (perf != 1u || bw != 1u)) {
        char msg[80]; snprintf(msg, sizeof msg, "GX vote p=%u b=%u err=%d -> fallback", perf, bw, rc); logRow(4, msg);
        const uint32_t fb[3] = {1u, 1u, 1u};
        rc = hfiExchange(hfi, 30, fb, 3, false, true, nullptr);
        if (!rc) { perf=fb[1]; bw=fb[2]; }
    }
    if (rc != 0) {
        char msg[80]; snprintf(msg, sizeof msg, "GX vote err=%d", rc); logRow(4, msg); return -1;
    }
    caiGxAck=perf; caiBwAck=bw;
    native_gpu_dcvs[1]=perf;
    // OOB GPU_SET: request bit 30, ack bit 31
    mmioWr32(0x03d7e650u, 1u << 30);
    bool acked = false;
    for (unsigned p = 0; p < 10000; ++p) {
        uint32_t irq = 0;
        mmioRd32(0x03d7e648u, &irq);
        if (irq & (1u << 31)) { acked = true; break; }
        IODelay(10);
    }
    if (!acked) { logRow(4, "GX OOB ack timeout"); return -2; }
    mmioWr32(0x03d7e644u, 1u << 31); // clear ack

    uint32_t gxSt = 0;
    bool gxReady = false;
    for (unsigned p = 0; p < 10000; ++p) {
        mmioRd32(0x03d7e340u, &gxSt);
        if (!(gxSt & 3u)) { gxReady = true; break; }
        IODelay(10);
    }
    if (!gxReady) {
        char msg[80]; snprintf(msg, sizeof msg, "GX status timeout st=%x", gxSt); logRow(4, msg); return -3;
    }
    uint32_t rbbm = gpuRd(0x210);
    char msg[80];
    snprintf(msg, sizeof msg, "GX ON gx=%x rbbm=%08x perf=%u/%u", gxSt, rbbm, perf, bw);
    logRow(4, msg);
    return 0;
}

// Run SM8650 A750 gen7_9_1 register init (h7c_ops[]) + SQE/AQE base + interrupt mask.
// A7xx dword offsets and BR/BV selectors from v424 PadA750Cp.inc.
static constexpr uint32_t kPipeSelect = 0xa00, kGrasMode = 0x8602, kRbbmMode = 0x534;
static bool configureA750Pipes() {
    gpuWr(kRbbmMode, 1);
    bool ok = true;
    for (unsigned pipe = 1; pipe <= 2; ++pipe) {
        gpuWr(kPipeSelect, pipe << 12);
        gpuWr(kGrasMode, 3u << 5);
        if (gpuRd(kGrasMode) != (3u << 5)) ok = false;
    }
    gpuWr(kPipeSelect, 0);
    return ok;
}
int sm8650GpuHwInit() {
    // Release GBIF halt first.
    gpuWr(0x03c45, 0); (void)gpuRd(0x03c45);
    gpuWr(0x00016, 0); (void)gpuRd(0x00016);

    for (unsigned i = 0; i < H7C_OPS; ++i) {
        const struct h7c_op &op = h7c_ops[i];
        if (op.kind == 1) {
            uint32_t cur = 0;
            mmioRd32(op.address, &cur);
            mmioWr32(op.address, (cur & ~op.mask) | op.value);
        } else if (op.kind == 3) {
            bool ok = false;
            for (unsigned p = 0; p < H7C_POLLS; ++p) {
                uint32_t v = 0;
                mmioRd32(op.address, &v);
                if ((v & op.verify) == op.value) { ok = true; break; }
                IODelay(10);
            }
            if (!ok) {
                char msg[80];
                snprintf(msg, sizeof msg, "HwInit poll timeout op=%u %s", i, op.name);
                logRow(5, msg);
                return -1;
            }
        } else {
            mmioWr32(op.address, op.value);
        }
    }
    if (!configureA750Pipes()) return -1;
    // Program SQE + AQE instruction bases and RBBM interrupt mask.
    gpuWr64(0x00830, gGpuBuffers[0].iova);                      // CP_SQE_INSTR_BASE (0x3d020c0)
    gpuWr64(0x00b70, gGpuBuffers[0].iova + kAqeOffsetInSqeBuf); // CP_AQE_INSTR_BASE (0x3d02dc0)
    gpuWr(0x00038, 0x33d283c2u);                                // RBBM_INT_0_MASK
    return 0;
}

// Build A750 gen7_9_1 powerup register list into gGpuBuffers[3] (h7c_power_regs[]).
void buildA750PwrupList() {
    volatile uint32_t *words = reinterpret_cast<volatile uint32_t *>(gGpuCpu[3]);
    for (unsigned i = 0; i < H7C_WORDS; ++i) words[i] = 0;
    static_assert(H7C_WORDS == 4 + 2 * H7C_PAIRS && (H7C_WORDS + 6) * 4 <= GpuPageBytes);
    words[3] = H7C_IFPC | (H7C_PREEMPT << 8) | (2u << 16);
    for (unsigned pipe = 1; pipe <= 2; ++pipe) {
        const unsigned base = H7C_WORDS + (pipe - 1) * 3;
        words[base] = pipe << 12;
        words[base + 1] = kGrasMode;
        words[base + 2] = 3u << 5;
    }
    for (unsigned i = 0; i < H7C_PAIRS; ++i) {
        uint32_t v = 0;
        mmioRd32(h7c_power_regs[i].address, &v);
        words[4 + i * 2] = (h7c_power_regs[i].address - 0x03d00000u) / 4u;
        words[5 + i * 2] = v;
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

// Qualcomm SIP SMC for ZAP PAS13, secure-CX init, and CP SMMU aperture.
ScmRes scmCall(uint64_t fn, uint64_t arginfo, uint64_t p0, uint64_t p1, uint64_t p2, uint64_t p3) {
    uint64_t first = fn, a6 = 0;
    for (unsigned resume = 0, busy = 0; resume < 10000;) {
        register uint64_t x0 asm("x0") = first, x1 asm("x1") = arginfo, x2 asm("x2") = p0, x3 asm("x3") = p1;
        register uint64_t x4 asm("x4") = p2, x5 asm("x5") = p3, x6 asm("x6") = a6, x7 asm("x7") = 0;
        asm volatile("smc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7)
                     :: "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory");
        if (x0 == 1) { first = 1; a6 = x6; ++resume; continue; }
        if (int64_t(x0) == -12 && busy++ < 20) { first = fn; a6 = 0; IOSleep(30); continue; }
        return ScmRes{int64_t(x0), x1};
    }
    return ScmRes{-1000, 0};
}

void openCpAperture() {
    // qcom_scm_set_gpu_smmu_aperture: check availability (0x42000601), then open CB0 aperture (0x42000c1b).
    const ScmRes avail = scmCall(0x42000601ULL, 1u, 0x02000000ULL | (0x0cu << 8) | 0x1bu, 0, 0, 0);
    if (&native_adreno_cp_aperture) native_adreno_cp_aperture[0] = avail.a0 ? uint32_t(avail.a0) : uint32_t(avail.a1);
    if (avail.a0 || !avail.a1) {
        if (&native_adreno_cp_aperture) native_adreno_cp_aperture[1] = 0xffffffffu;
        logRow(8, "CP aperture unavailable (CPU TTBR0)");
        return;
    }
    const ScmRes open = scmCall(0x42000c1bULL, 4u, 0xffff0000ULL, 0xffffffffULL, 0xffffffffULL, 0xffffffffULL);
    if (&native_adreno_cp_aperture) native_adreno_cp_aperture[1] = uint32_t(open.a0);
    char msg[52];
    snprintf(msg, sizeof msg, "CP aperture scm=%lld", (long long)open.a0);
    logRow(8, msg);
}
constexpr uint64_t kScmPil(uint32_t cmd) { return 0x42000000ULL | (0x02ULL << 8) | cmd; }
uint32_t rd32le(const uint8_t *p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }
uint16_t rd16le(const uint8_t *p) { return uint16_t(p[0] | (p[1] << 8)); }

int loadZapAndLeaveSecure() {
    const uint8_t *fw = &native_adreno_zap_image_size ? native_adreno_zap_image : nullptr;
    const uint64_t size = fw ? native_adreno_zap_image_size : 0;
    if (!fw || size < 52 || fw[0] != 0x7f || fw[1] != 'E' || fw[2] != 'L' || fw[3] != 'F' || fw[4] != 1) return -1;
    const uint32_t phoff = rd32le(fw + 28);
    const unsigned phent = rd16le(fw + 42), phnum = rd16le(fw + 44);
    if (phent != 32 || phnum < 2 || phnum > 16 || phoff + uint64_t(phnum) * 32 > size) return -2;
    auto ph = [&](unsigned i, unsigned f) { return rd32le(fw + phoff + i * 32 + f * 4); };
    unsigned hash = 0;
    for (unsigned i = 1; i < phnum && !hash; ++i) if (((ph(i, 6) >> 24) & 7) == 2) hash = i;
    if (!hash) return -3;
    uint64_t lo = ~0ULL, hi = 0;
    bool relocate = false;
    for (unsigned i = 0; i < phnum; ++i) {
        if (ph(i, 0) != 1 || ((ph(i, 6) >> 24) & 7) == 2 || !ph(i, 5)) continue;
        if (ph(i, 6) & (1u << 27)) relocate = true;
        if (ph(i, 3) < lo) lo = ph(i, 3);
        const uint64_t end = (uint64_t(ph(i, 3)) + ph(i, 5) + 0xfffULL) & ~0xfffULL;
        if (end > hi) hi = end;
    }
    if (lo >= hi || hi - lo > kZapBytes) return -4;
    const uint64_t ehdr = ph(0, 4), hashBytes = ph(hash, 4), hashOff = ph(hash, 1);
    if (ehdr > size || hashOff + hashBytes > size || ehdr + hashBytes > 0x4000) return -5;
    const size_t metaBytes = size_t((ehdr + hashBytes + 0xfffULL) & ~0xfffULL);
    if (gZapMetadata.allocate(metaBytes, 40, true, metaBytes) != kIOReturnSuccess || gZapMetadata.spanCount() != 1) return -6;
    uint8_t *meta = static_cast<uint8_t *>(gZapMetadata.mapping());
    memcpy(meta, fw, size_t(ehdr));
    memcpy(meta + ehdr, fw + hashOff, size_t(hashBytes));
    if (gZapMetadata.publishForDevice(0, metaBytes, true) != kIOReturnSuccess) return -7;

    ScmRes r = scmCall(kScmPil(0x01), 2u | (2u << 6), kGpuPasId, gZapMetadata.spans()[0].physical, 0);
    if (r.a0 || r.a1) {
        char msg[80]; snprintf(msg, sizeof msg, "ZAP init err a0=%lld a1=%llx", (long long)r.a0, (unsigned long long)r.a1);
        logRow(7, msg); return -8;
    }
    if (relocate) {
        r = scmCall(kScmPil(0x02), 3u, kGpuPasId, kZapPhys, hi - lo);
        if (r.a0 || r.a1) {
            char msg[80]; snprintf(msg, sizeof msg, "ZAP mem_setup err a0=%lld a1=%llx", (long long)r.a0, (unsigned long long)r.a1);
            logRow(7, msg); return -9;
        }
    }
    {
        IODeviceMemory *m = IODeviceMemory::withRange(kZapPhys, kZapBytes);
        OSSharedPtr<IOMemoryMap> map;
        if (m) { map = OSSharedPtr<IOMemoryMap>(m->map(kIOMapAnywhere | kIOMapWriteCombineCache), OSNoRetain); m->release(); }
        if (!map) return -10;
        volatile uint8_t *reg = reinterpret_cast<volatile uint8_t *>(map->getVirtualAddress());
        const uint64_t base = relocate ? lo : kZapPhys;
        for (unsigned i = 0; i < phnum; ++i) {
            if (ph(i, 0) != 1 || ((ph(i, 6) >> 24) & 7) == 2 || !ph(i, 5)) continue;
            const uint64_t at = uint64_t(ph(i, 3)) - base, file = ph(i, 4), mem = ph(i, 5), off = ph(i, 1);
            for (uint64_t b = 0; b < file; ++b) reg[at + b] = fw[off + b];
            for (uint64_t b = file; b < mem; ++b) reg[at + b] = 0;
        }
        __asm__ volatile("dsb sy" ::: "memory");
    }
    r = scmCall(kScmPil(0x05), 1u, kGpuPasId, 0, 0);
    if (r.a0 || r.a1) {
        char msg[80]; snprintf(msg, sizeof msg, "ZAP auth err a0=%lld a1=%llx", (long long)r.a0, (unsigned long long)r.a1);
        logRow(7, msg); return -11;
    }
    // Leave CP secure mode: CP_SET_SECURE_MODE (0x66) 0
    uint32_t words[2] = {};
    uint32_t fence = 0, seen = 0;
    if (AdrenoPM4Type7(0x66, 1, &words[0]) != AdrenoPM4Success || gRing.submit(words, 2, &fence)) return -12;
    const NativeAdrenoRingClock clock{nullptr, nowUs, ringIdle};
    if (gRing.wait(fence, &clock, 200000, &seen)) return -13;
    gZapDone = true;
    logRow(7, "ZAP PAS13 auth + CP non-secure OK");
    return 0;
}

// The governor owns the busy-counter snapshot. The IRQ only retires work.
static uint64_t padBlockDeadline, padBlockEpoch;
static bool caiGxReadable() {
    uint32_t f=~0u, st=~0u;
    return mmioRd32(0x03d8ec40u,&f) && !f && mmioRd32(0x03d7e340u,&st) && !(st&3u);
}
static unsigned caiEnableCounters() {
    if (!caiGxReadable() || gpuRd(0x507)!=0) return 0;
    const unsigned ctrl=gpuRd(0x500);
    if (!ctrl) gpuWr(0x500,1);
    if (gpuRd(0x500)!=1) return 0;
    const unsigned sel=gpuRd(0x1f841), enable=gpuRd(0x1f840), mask=gpuRd(0x23b0e);
    if (sel==~0u || enable==~0u || mask==~0u) return 1;
    if (!(enable&1u)) {
        gpuWr(0x23b0e,0xff000000u);
        gpuWr(0x1f841,(sel&~255u)|0x20u);
        gpuWr(0x1f840,enable|1u);
    }
    return (gpuRd(0x1f840)&1u) && (gpuRd(0x1f841)&255u)==0x20u &&
        gpuRd(0x23b0e)==0xff000000u ? 2u : 1u;
}
void gpuIrqHandler(void *) {
    const uint32_t status = gpuRd(0x00201); // RBBM_INT_0_STATUS
    if (status) {
        gIrqEmpty = 0;
        gpuWr(0x00037, status); // RBBM_INT_CLEAR_CMD
        if (native_adreno_gpu_interrupt) native_adreno_gpu_interrupt(status);
    } else if (++gIrqEmpty > 100000) {
        // Guard against an unacked level IRQ storm if RBBM_INT_0_STATUS reads 0.
        gpuWr(0x00038, 0);
    }
    __atomic_fetch_add(&gIrqCount, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&gRingWaiters, __ATOMIC_SEQ_CST))
        thread_wakeup(reinterpret_cast<event_t>(const_cast<uint32_t *>(&gIrqCount)));
}

IOReturn gpuRestart(void *, NativeAdrenoRing *ring, uint32_t completed) {
    if (!ring) return kIOReturnBadArgument;
    padStopCounters(); // quiesce counter transactions before reset
    __atomic_add_fetch(&padBlockEpoch, uint64_t(1), __ATOMIC_ACQ_REL);
    __atomic_store_n(&padBlockDeadline, uint64_t(0), __ATOMIC_RELEASE);
    gpuWr(0x00808, 3u);
    (void)gpuRd(0x00808);
    (void)ring->busHalt(true, 1000000);
    gpuWr(0x00018, 1u);
    (void)gpuRd(0x00018);
    IODelay(100);
    gpuWr(0x00018, 0u);
    (void)gpuRd(0x00018);
    IODelay(1);
    if (sm8650GpuHwInit() != 0) return kIOReturnIOError;
    IOReturn st = ring->restart(completed);
    if (st != kIOReturnSuccess) return st;
    gpuWr64(0x00a98, gGpuBuffers[2].iova + 8); // CP_BV_RB_RPTR_ADDR
    gpuWr(0x00808, 1u);                        // CP_SQE_CNTL = 1
    const NativeAdrenoRingIo rio{nullptr, ringWrite, ringRead, ringBarrier, nullptr, nullptr};
    const NativeAdrenoRingClock rclock{nullptr, nowUs, ringIdle};
    const NativeAdrenoCpInitConfig cpCfg{gGpuBuffers[0].iova, gGpuBuffers[3].iova, 1};
    NativeAdrenoCpInit reinit;
    uint32_t fence = 0;
    st = reinit.run(&rio, ring, &cpCfg, &fence, false);
    if (st != kIOReturnSuccess) return st;
    st = ring->idle(&rclock, 1000000);
    if (st != kIOReturnSuccess) return st;
    if (gZapDone) {
        uint32_t words[2] = {};
        if (AdrenoPM4Type7(0x66, 1, &words[0]) != AdrenoPM4Success) return kIOReturnError;
        st = ring->submitUnfenced(words, 2);
        if (st != kIOReturnSuccess) return st;
        st = ring->idle(&rclock, 1000000);
        if (st != kIOReturnSuccess) return st;
    }
    return kIOReturnSuccess;
}

void publishMetalService() {
    if (!native_adreno_accelerator_static_init || !native_adreno_accelerator_allocate ||
        !native_adreno_accelerator_instance_size) {
        logRow(9, "Metal: accelerator symbols nolink");
        return;
    }
    const kern_return_t kr = OSKextLoadKextWithIdentifier("com.apple.iokit.IOGPUFamily");
    if (kr != KERN_SUCCESS) {
        char msg[80]; snprintf(msg, sizeof msg, "Metal: IOGPUFamily load err=%x", unsigned(kr));
        logRow(9, msg); return;
    }
    const OSSymbol *name = OSSymbol::withCString("IOAcceleratorES");
    const OSMetaClass *parent = name ? OSMetaClass::getMetaClassWithName(name) : nullptr;
    OSSafeReleaseNULL(name);
    if (!parent || parent->getClassSize() != 136) { logRow(9, "Metal: IOAcceleratorES metaclass invalid"); return; }
    void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!handle) { logRow(9, "Metal: preModLoad failed"); return; }
    native_adreno_accelerator_static_init();
    if (OSMetaClass::postModLoad(handle) != kIOReturnSuccess) { logRow(9, "Metal: postModLoad failed"); return; }
    IOService *acc = native_adreno_accelerator_allocate();
    if (!acc || !acc->init()) { if (acc) acc->release(); logRow(9, "Metal: acc init failed"); return; }
    acc->setProperty("MetalPluginName", "NativeAdrenoMetal");
    acc->setProperty("NativeSandboxGrantProcess", "*");
    acc->setProperty("MetalPluginClassName", "NativeAdrenoMetalDevice");
    acc->setProperty("IOGLBundleName", "AppleMetalOpenGLRenderer");
    const bool gles=acc->setProperty("IOGLESMetalBundleName","AppleMetalGLRenderer");
    if(!gles) IOLog("[UniXNU-FIX][Stage-R3][GLES] FALLBACK IORegistry setProperty failed, retaining Metal\n");
    else if(bootArg("unixnu-fix-log",1))
        IOLog("[UniXNU-FIX][Stage-R3][GLES] IOGLESMetalBundleName=AppleMetalGLRenderer set=1\n");
    IOService *parentSvc = native_adreno_published_service ? native_adreno_published_service() : nullptr;
    if (!parentSvc) parentSvc = IOService::getPlatform();
    if (!acc->attach(parentSvc)) { acc->release(); logRow(9, "Metal: attach failed"); return; }
    acc->registerService();
    logRow(9, "Metal: IOAcceleratorES + NativeAdrenoMetal registered!");
}

void sm8650CpuFreqBoost() {
    if (!bootArg("cpufreq", 1)) return;
    // SM8650 EPSS CPU domains: 0x17d91000 (2x A520), 0x17d92000 (3x A720), 0x17d93000 (2x A720), 0x17d94000 (1x X4)
    static const struct { uint64_t phys; unsigned cpus; } kDomains[4] = {
        {0x17d91000ULL, 2}, {0x17d92000ULL, 3}, {0x17d93000ULL, 2}, {0x17d94000ULL, 1},
    };
    for (unsigned d = 0; d < 4; ++d) {
        volatile uint8_t *va = nullptr;
        OSSharedPtr<IOMemoryMap> m = mapMmio(kDomains[d].phys, 0x1000, &va);
        if (!m || !va) continue;
        auto rd = [&](uint32_t off) -> uint32_t {
            uint32_t v = *reinterpret_cast<volatile uint32_t *>(va + off);
            __asm__ volatile("dsb ld" ::: "memory");
            return v;
        };
        auto wr = [&](uint32_t off, uint32_t v) {
            *reinterpret_cast<volatile uint32_t *>(va + off) = v;
            __asm__ volatile("dsb sy" ::: "memory");
        };
        if (!(rd(0x00u) & 1u)) continue;
        uint32_t best = 0, lastValid = 0, prevL = 0;
        for (uint32_t i = 0; i < 40; ++i) {
            const uint32_t row = rd(0x100u + 4u * i);
            const uint32_t l = row & 0xffu;
            if (!l || (i > 0 && l == prevL)) break;
            prevL = l;
            lastValid = i;
            if (((row >> 16) & 7u) != 1u) best = i; // highest non-turbo OPP
        }
        const uint32_t pick = best ? best : lastValid;
        if (pick) {
            const bool perCore = (rd(0xb0u) & 1u) != 0;
            const unsigned n = perCore ? kDomains[d].cpus : 1u;
            for (unsigned c = 0; c < n; ++c) wr(0x320u + 4u * c, pick);
        }
    }
    // SM8650 EPSS L3 cache frequency domain (0x17d90000): vote highest LUT level.
    volatile uint8_t *l3va = nullptr;
    OSSharedPtr<IOMemoryMap> l3m = mapMmio(0x17d90000ULL, 0x1000, &l3va);
    if (l3m && l3va) {
        auto rd = [&](uint32_t off) -> uint32_t {
            uint32_t v = *reinterpret_cast<volatile uint32_t *>(l3va + off);
            __asm__ volatile("dsb ld" ::: "memory");
            return v;
        };
        if (rd(0x00u) & 1u) {
            uint32_t lastValid = 0, prevL = 0;
            for (uint32_t i = 0; i < 40; ++i) {
                const uint32_t row = rd(0x100u + 4u * i);
                const uint32_t l = row & 0xffu;
                if (!l || (i > 0 && l == prevL)) break;
                prevL = l;
                lastValid = i;
            }
            if (lastValid) {
                *reinterpret_cast<volatile uint32_t *>(l3va + 0x90u) = lastValid;
                __asm__ volatile("dsb sy" ::: "memory");
            }
        }
    }
}

static constexpr uint32_t padBusyLow=0x1f844;
static constexpr unsigned padTopLevel = sizeof(padGpuMHz) / sizeof(padGpuMHz[0]) - 1;

// A750 CP ALWAYS_ON is 19.2 MHz. No MMIO, sleeping or HFI calls during retirement.
// Track only confirmed compositor jobs retiring during direct interaction.
static struct {
    uint32_t jobs, late, near;
} caiCost;
static uint64_t caiTouchLastAbs;
static constexpr uint64_t caiInertiaNs = 320000000ull;
static uint64_t caiInputEdgeAbs;
// A short tap can be over before the first application buffer is submitted.
// Only actual HID edges extend this window. Jobs and polling cannot renew it.
static inline bool caiGpuRecentEdge(uint64_t now) {
    const uint64_t edge = __atomic_load_n(&caiInputEdgeAbs, __ATOMIC_ACQUIRE);
    if (!edge || now < edge) return false;
    uint64_t age;
    absolutetime_to_nanoseconds(now - edge, &age);
    return age <= 48000000ull;
}
static inline uint32_t caiGpuPanelHz() {
    const int hz = __atomic_load_n(&opd2404_panel_active_hz, __ATOMIC_RELAXED);
    return (hz == 120 || hz == 144) ? static_cast<uint32_t>(hz) : 0u;
}
static inline bool caiGpuPanel144() {
    return caiGpuPanelHz() != 0u;
}
static inline bool caiGpuInteraction() {
    if (!caiGpuPanel144()) return false;
    if (__atomic_load_n(&native_touch_contacts,__ATOMIC_RELAXED)!=0) {
        __atomic_store_n(&caiTouchLastAbs, mach_absolute_time(), __ATOMIC_RELAXED);
        return true;
    }
    return false;
}
static inline bool caiGpuTouchOrInertia(uint64_t now, uint64_t swapAgeNs, bool &touchDown) {
    touchDown = false;
    if (!caiGpuPanel144()) return false;
    if (__atomic_load_n(&native_touch_contacts,__ATOMIC_RELAXED)!=0) {
        __atomic_store_n(&caiTouchLastAbs, now, __ATOMIC_RELAXED);
        touchDown = true;
        return true;
    }
    if (caiGpuRecentEdge(now)) return true;
    const uint64_t lastTouch = __atomic_load_n(&caiTouchLastAbs, __ATOMIC_RELAXED);
    if (!lastTouch || now < lastTouch || swapAgeNs > 40000000ull) return false;
    uint64_t touchAgeNs = UINT64_MAX;
    absolutetime_to_nanoseconds(now - lastTouch, &touchAgeNs);
    return touchAgeNs <= caiInertiaNs;
}
static void caiGpuJobCost(unsigned status,uint64_t start,uint64_t end,unsigned replays,bool compositor) {
    if(!compositor || status!=31u || replays || !start || end<=start || end-start>=19200000ull) return;
    bool active = caiGpuInteraction();
    if (!active && caiGpuPanel144()) {
        const uint64_t lastTouch = __atomic_load_n(&caiTouchLastAbs, __ATOMIC_RELAXED);
        const uint64_t now = mach_absolute_time();
        if (caiGpuRecentEdge(now)) active = true;
        else if (lastTouch && now >= lastTouch) {
            uint64_t touchAgeNs = UINT64_MAX;
            absolutetime_to_nanoseconds(now - lastTouch, &touchAgeNs);
            active = (touchAgeNs <= caiInertiaNs);
        }
    }
    if (!active) return;
    const uint64_t elapsed=end-start;
    const uint32_t hz=caiGpuPanelHz();
    const uint64_t frame=19200000ull/(hz?hz:120u);
    if(elapsed>frame) __atomic_fetch_add(&caiCost.late,1u,__ATOMIC_RELAXED);
    if(elapsed>=100000u) __atomic_fetch_add(&caiCost.near,1u,__ATOMIC_RELAXED);
    __atomic_fetch_add(&caiCost.jobs,1u,__ATOMIC_RELEASE);
}
struct CaiGpuDemand {
    unsigned jobs=0,near=0,late=0,previousMBps=0;
    bool active=false;
    // The compositor can request a fence check on an otherwise cheap frame.
    // Reserve the top OPP for measured overruns and repeated GPU misses.
    unsigned update(bool allowed, bool wake, bool firstHint, unsigned latches, unsigned misses,
                    uint64_t now, uint64_t swapAgeNs, unsigned levelCap, unsigned busy) {
        const unsigned count=__atomic_load_n(&caiCost.jobs,__ATOMIC_ACQUIRE);
        const unsigned close=__atomic_load_n(&caiCost.near,__ATOMIC_RELAXED);
        const unsigned over=__atomic_load_n(&caiCost.late,__ATOMIC_RELAXED);
        const bool rendered=jobs!=count, pressure=near!=close, overrun=late!=over;
        jobs=count;
        near=close;
        late=over;
        bool touchDown=false;
        const bool interactive=caiGpuTouchOrInertia(now, swapAgeNs, touchDown);
        const bool demand=rendered || wake || firstHint || latches || swapAgeNs<=16000000ull;
        active=allowed && interactive && demand && levelCap==padTopLevel;
        if(!active) {
            previousMBps=0;
            return 0;
        }
        if (overrun || misses >= 1u || pressure) return levelCap;
        const unsigned floor = busy >= 35u ? 10u :
            touchDown ? (firstHint || wake ? 9u : 8u) : 7u;
        return floor < levelCap ? floor : levelCap;
    }
};

static inline unsigned caiGpuWakeLevel(bool touch, bool animating, unsigned busy,
                                       int temperature, unsigned ceiling) {
    unsigned wake = busy >= 55u ? 10u : (touch || animating) ? 8u : 6u;
    if (temperature >= 860 && wake > 6u) wake = 6u;
    else if (temperature >= 820 && wake > 8u) wake = 8u;
    return wake < ceiling ? wake : ceiling;
}
static uint32_t padDcvsState;
// Extend the idle timeout only at the lowest OPP with both event sources
// armed. This is shorter than the GBIF meter's 200 ms validity limit.
// Unified structured observability macros for Stages 1-4.
// One-click disable after live hardware signoff:
//   1. Compile-time: set `#define UNIXNU_FIX_DEBUG_LOG 0` below to strip all
//      normal state-transition logs while keeping FALLBACK / error logs.
//   2. Boot-time: append `unixnu-fix-log=0` to `unixnu.toml` `args` to silence
//      normal `[UniXNU-FIX]` transition logs without recompiling.
#ifndef UNIXNU_FIX_DEBUG_LOG
#define UNIXNU_FIX_DEBUG_LOG 1
#endif

__attribute__((unused)) static inline bool unixnu_fix_log_enabled(void) {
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

struct PadGpuIdle {
    uint64_t quietNs = 0;
    unsigned mean = 100;

    unsigned interval(bool asleep, bool extended, bool armed, bool interactive, unsigned level) const {
        if (asleep) return 400u; // TSENS safety poll; busy window must stay <= 1 s
        if (interactive) return 6;
        if (!extended) return 32;
        if (!armed || level > 3u || mean >= 3u) return 12;
        return level == 1u && quietNs >= 192000000ull ? 96u : 32u;
    }

    void account(uint64_t ns, uint64_t busyNs, unsigned avg, bool parked) {
        mean = avg;
        if (!parked || busyNs > 50000u || avg != 0u) quietNs = 0;
        else if (quietNs < 192000000ull) quietNs += ns;
    }
};
extern "C" volatile uint32_t opd2404_gpu_busy_pct;
volatile uint32_t opd2404_gpu_busy_pct;
static uint64_t padLastDisplayWait;
static int opd2404_gpu_display_wake=1,opd2404_gpu_measured_bw=1;
static int opd2404_gpu_min_level=0,opd2404_gpu_max_level=0;
static unsigned padA750GraphicsReady;
static uint64_t padPendingDisplayWait;
static uint64_t padPendingSubmitWake;
static uint32_t padPendingControl;
static uint32_t padGovernorArmed;
static uint32_t padGpuAverageBwState;
static uint32_t padBusMeterState, padBusRejected;
static uint32_t padBusVoteFailures;
static int padDcvsTemperature, padDcvsTemp0, padDcvsTempMin;
static uint32_t padWarmLimitSamples, padCoolingSamples;
static uint32_t padSensorRetriesRecovered, padInvalidSensors, padInvalidBusySamples, padHotSamples;

extern "C" volatile uint32_t native_adreno_job_time[8];
extern "C" volatile int32_t opd2404_thermal_now[8];
extern "C" uint32_t opd2404_display_cadence[11];
extern "C" uint32_t opd2404_direct_latches;
extern "C" volatile uint32_t native_hid_input_events[8] __attribute__((weak));
extern "C" volatile uint64_t native_adreno_fence_wake[8];
extern "C" volatile uint64_t native_adreno_wait_outer[5];
extern "C" uint32_t caiFenceRecheck;
extern "C" volatile uint32_t native_adreno_vm_fail[4];
extern "C" volatile uint32_t opd2404_smmu_observe_diag[15];
extern "C" volatile uint32_t native_adreno_recovery[8];
extern "C" volatile uint32_t native_adreno_recover_trace[4];
extern "C" volatile uint32_t native_adreno_unstick[15];

// Only the governor submits HFI votes. The display workloop coalesces retries
// for its current sampling interval and wakes the governor if it can accelerate.
enum : unsigned { padArmControl = 1, padArmSubmit = 2, padArmFence = 4 };
enum : unsigned { padInputDown = 1, padPanelChange = 2 };

static void padWakeControl(unsigned event)
{
    if (!__atomic_fetch_or(&padPendingControl, event, __ATOMIC_SEQ_CST) &&
        (__atomic_load_n(&padGovernorArmed, __ATOMIC_SEQ_CST) & padArmControl))
        thread_wakeup(event_t(&padGovernorArmed));
}

extern "C" void cai_gpu_input_edge(bool down)
{
    if (!__atomic_load_n(&padA750GraphicsReady, __ATOMIC_ACQUIRE) ||
        !caiGpuPanel144() || opd2404_gop_asleep()) return;
    __atomic_store_n(&caiInputEdgeAbs, mach_absolute_time(), __ATOMIC_RELEASE);
    if (down) padWakeControl(padInputDown);
}

extern "C" void cai_gpu_display_changed()
{
    if (!__atomic_load_n(&padA750GraphicsReady, __ATOMIC_ACQUIRE)) return;
    if (opd2404_gop_asleep()) __atomic_store_n(&caiInputEdgeAbs, uint64_t(0), __ATOMIC_RELEASE);
    padWakeControl(padPanelChange);
}

static bool padInputDemand(uint32_t control, bool submit, bool fence, uint64_t now)
{
    return ((control & padInputDown) || submit || fence) && caiGpuRecentEdge(now) &&
           !opd2404_gop_asleep();
}

static void padSignalDisplayWait()
{
    const uint64_t now = mach_absolute_time();
    __atomic_store_n(&padLastDisplayWait, now, __ATOMIC_RELAXED);
    // Keep the age of the latest retry, but only the first wakes the governor.
    if (__atomic_load_n(&padPendingDisplayWait, __ATOMIC_SEQ_CST)) return;
    uint64_t empty = 0;
    if (__atomic_compare_exchange_n(&padPendingDisplayWait, &empty, now, false,
            __ATOMIC_SEQ_CST, __ATOMIC_RELAXED) && (__atomic_load_n(&padGovernorArmed, __ATOMIC_SEQ_CST) & padArmFence))
        thread_wakeup(event_t(&padGovernorArmed));
}

// Cover level 6 during the first frames of an interaction. A steady 578 MHz
// workload without a recent input edge keeps the existing polling cadence.
static void padNotifyGpuSubmit()
{
    if (!__atomic_load_n(&padA750GraphicsReady, __ATOMIC_RELAXED)) return;
    const auto level = __atomic_load_n(&native_gpu_dcvs[1], __ATOMIC_RELAXED);
    // A pending wake already covers this write. Keep the CAS below for
    // concurrent producers racing to publish the first timestamp.
    if (level > 6u || __atomic_load_n(&padPendingSubmitWake, __ATOMIC_SEQ_CST)) return;
    const uint64_t now = mach_absolute_time();
    if (level == 6u && !caiGpuRecentEdge(now)) return;
    uint64_t empty = 0;
    if (__atomic_compare_exchange_n(&padPendingSubmitWake, &empty, now, false,
            __ATOMIC_SEQ_CST, __ATOMIC_RELAXED) && (__atomic_load_n(&padGovernorArmed, __ATOMIC_SEQ_CST) & padArmSubmit))
        thread_wakeup(event_t(&padGovernorArmed));
}

static bool padWaitForGpuEvent(uint64_t deadline, unsigned mask)
{
    if (assert_wait_deadline(event_t(&padGovernorArmed), THREAD_UNINT, deadline) != THREAD_WAITING)
        return false;
    __atomic_store_n(&padGovernorArmed, mask, __ATOMIC_SEQ_CST);
    bool early = true;
    if (__atomic_load_n(&padPendingControl, __ATOMIC_SEQ_CST) ||
        ((mask & padArmFence) && __atomic_load_n(&padPendingDisplayWait, __ATOMIC_SEQ_CST)) ||
        ((mask & padArmSubmit) && __atomic_load_n(&padPendingSubmitWake, __ATOMIC_SEQ_CST)))
        clear_wait(current_thread(), THREAD_AWAKENED);
    else
        early = thread_block(THREAD_CONTINUE_NULL) == THREAD_AWAKENED;
    __atomic_store_n(&padGovernorArmed, 0u, __ATOMIC_RELEASE);
    return early;
}

static void padWaitForDisplayDemand(bool eligible, unsigned intervalMs, uint64_t previousTime)
{
    const bool enabled = eligible && __atomic_load_n(&opd2404_gpu_display_wake, __ATOMIC_RELAXED);
    uint64_t deadline;
    clock_interval_to_deadline(intervalMs, kMillisecondScale, &deadline);
    // Panel resume and first contact must interrupt even an otherwise
    // ineligible 400 ms sleep. Eligibility still governs submissions/fences.
    if (!padWaitForGpuEvent(deadline, enabled ? padArmControl | padArmSubmit | padArmFence : padArmControl) ||
        !enabled || mach_absolute_time() >= deadline ||
        __atomic_load_n(&padPendingControl, __ATOMIC_ACQUIRE) ||
        __atomic_load_n(&padPendingSubmitWake, __ATOMIC_ACQUIRE)) return;
    // Integrate a fence-only hint for 2 ms. Ignore the pending fence itself
    // but let a submission or first contact interrupt the remaining wait.
    uint64_t minimum;
    nanoseconds_to_absolutetime(2000000, &minimum);
    if (mach_absolute_time() - previousTime < minimum)
        (void)padWaitForGpuEvent(previousTime + minimum, padArmControl | padArmSubmit);
}

static bool padGpuTemperature(uintptr_t base, int &hottest)
{
    hottest = -400;
    int coolest = 1500;
    int temp0 = -400;
    // Signed deci-Celsius. The bound stock thermal zones use TSENS2 IDs 1..8 (gpuss-0..7).
    for (unsigned id = 1; id <= 8; ++id) {
        const unsigned offset = 0xa0 + 4 * id;
        constexpr uint32_t valid = 1u << 21;
        uint32_t value = *reinterpret_cast<const volatile uint32_t *>(base+offset);
        // The stock TSENS2 driver can catch a conversion in progress. It
        // samples the same status register up to three times. Require VALID
        // on the accepted sample, including the last attempt.
        const bool retry = !(value & valid);
        for (unsigned attempt = 1; !(value & valid) && attempt < 3; ++attempt)
            value = *reinterpret_cast<const volatile uint32_t *>(base+offset);
        if (value == UINT32_MAX || !(value & valid)) return false;
        int temperature = value & 0xfff;
        if (temperature & 0x800) temperature -= 4096;
        if (temperature < -400 || temperature > 1500) return false;
        if (retry) __atomic_fetch_add(&padSensorRetriesRecovered, 1u, __ATOMIC_RELAXED);
        if (id == 1) temp0 = temperature;
        if (temperature > hottest) hottest = temperature;
        if (temperature < coolest) coolest = temperature;
    }
    __atomic_store_n(&padDcvsTemperature, hottest, __ATOMIC_RELAXED);
    __atomic_store_n(&padDcvsTemp0, temp0, __ATOMIC_RELAXED);
    __atomic_store_n(&padDcvsTempMin, coolest, __ATOMIC_RELAXED);
    return true;
}

static constexpr unsigned padDdrLevels = sizeof(padGpuDdrKbps) / sizeof(padGpuDdrKbps[0]);
static constexpr uint64_t padFullDdrKbps = uint64_t(padGpuDdrKbps[padDdrLevels - 1]) * 4;

// Gen7.9.1 GBIF PERF slots on this tablet count AXI1/0 writes and AXI1/0
// reads. The separate GBIF power counters share the enable register.
struct PadGpuBusMeter {
    static constexpr unsigned enableReg = 0x3cc0, selectReg = 0x3cc2, low0 = 0x3cc4;
    static constexpr unsigned beatSelectors = 47 | (46u << 8) | (35u << 16) | (34u << 24);
    uint32_t savedSelect = 0, previous[4]{};
    uint64_t start = 0;
    bool owned = false, valid = false;
    uint32_t mbps = 0;

    bool read(unsigned reg, uint32_t &value) {
        return caiGxReadable() && !ringRead(nullptr,reg,&value) && value!=0xdeadbeefu;
    }
    bool write(unsigned reg, uint32_t value) {
        return caiGxReadable() && !ringWrite(nullptr,reg,value) && !ringBarrier(nullptr);
    }
    bool enabledBits(uint32_t &bits) {
        return read(enableReg, bits) && bits!=UINT32_MAX;
    }
    bool selected() {
        uint32_t value;
        return read(selectReg, value) && value == beatSelectors;
    }
    bool restore() {
        uint32_t bits;
        // Never restore a selector over another user's enabled slots.
        return enabledBits(bits) && !(bits & 15u) && selected() && write(selectReg, savedSelect);
    }
    bool release() {
        uint32_t bits;
        // A shared meter is read-only. Revalidate both PERFs and their
        // selectors before clearing our four bits. Keep GBIF power bits.
        return !owned || (selected() && enabledBits(bits) && (bits & 15u) == 15u &&
                          write(enableReg, bits & ~15u) && restore());
    }
    bool prepare() {
        uint32_t bits;
        if (!enabledBits(bits) || !read(selectReg, savedSelect) || savedSelect == UINT32_MAX)
            return false;
        if (bits & 15u) return (bits & 15u) == 15u && savedSelect == beatSelectors;
        if (!write(selectReg, beatSelectors)) return false;
        // Refresh the shared register after programming the selector.
        if (!selected() || !enabledBits(bits) || (bits & 15u) || !write(enableReg, bits | 15u)) {
            (void)restore();
            return false;
        }
        owned = true;
        return true;
    }
    enum Action { run, park, stop, abandon };
    // 0 detached (can prepare), 1 attached, 2 counter failure, 3 HFI rejected.
    // The governor is the sole owner. Issue no new GBIF access after restart.
    __attribute__((noinline)) void update(Action action, uint64_t now, bool interactive) {
        unsigned state = __atomic_load_n(&padBusMeterState, __ATOMIC_RELAXED);
        if (state >= 2 || (!state && action != run)) return;
        // Only the governor changes start. An attached meter before its next
        // sample has no MMIO to serialize. A restart already visible here
        // must still retire the meter under the lock, even on an early tick.
        uint64_t ns = 0;
        if (action == run && state == 1 && start) {
            absolutetime_to_nanoseconds(now - start, &ns);
            if (ns < (interactive ? 13888888u : 50000000u) && padCountersReady()) return;
        }
        const auto flags = padCounterLock ? IOSimpleLockLockDisableInterrupt(padCounterLock) : 0;
        if (action == abandon || !padCounterLock || __atomic_load_n(&caiCounterMode,__ATOMIC_ACQUIRE) != 2u) {
            state = 2;
        } else if (action != run) {
            state = release() ? (action == park ? 0u : 3u) : 2u;
        } else if ((!state && !prepare()) || !sample(now,ns)) {
            (void)release();
            state = 2;
        } else {
            state = 1;
        }
        if (padCounterLock) IOSimpleLockUnlockEnableInterrupt(padCounterLock,flags);
        if (state != 1) *this = PadGpuBusMeter{};
        __atomic_store_n(&padBusMeterState, state, __ATOMIC_RELAXED);
        if (state >= 2)
            UNIXNU_FIX_FALLBACK("Stage-1","Power","GBIF","state=%u action=%u",state,unsigned(action));
    }
    bool sample(uint64_t now, uint64_t ns) {
        uint32_t enabled, selection;
        if (!read(enableReg, enabled) || enabled == UINT32_MAX || (enabled & 15u) != 15u ||
            !read(selectReg, selection) || selection != beatSelectors) return false;
        uint64_t beats = 0;
        for (unsigned i = 0; i < 4; ++i) {
            uint32_t current;
            if (!read(low0 + i, current)) return false;
            beats += uint32_t(current - previous[i]);
            previous[i] = current;
        }
        start = now;
        // At 66 GB/s even one channel cannot wrap its low word in 200 ms.
        // A domain reset or scheduling gap invalidates the affected window.
        valid = ns && ns <= 200000000 && beats * 32 <= (ns / 1000 + 1) * padFullDdrKbps / 1000;
        if (valid) {
            const uint64_t wholeBeatsPerUs = beats / (ns / 1000);
            const uint32_t measured = uint32_t((wholeBeatsPerUs * 32 * 1000000) >> 20);
            mbps = ((measured + 49) / 50) * 50;
        } else if (ns) __atomic_add_fetch(&padBusRejected, 1u, __ATOMIC_RELAXED);
        return true;
    }
};

static bool caiHfiFailed;

static bool padA750HfiLocked(){ return padCountersReady() && caiStockTables && !caiHfiFailed && caiGxReadable(); }
static bool padA750HfiHealthy(){
    if (!padCounterLock) return false;
    const auto flags = IOSimpleLockLockDisableInterrupt(padCounterLock);
    const bool ok = padA750HfiLocked();
    IOSimpleLockUnlockEnableInterrupt(padCounterLock,flags);
    return ok;
}
static int caiHfiVote(unsigned id,const uint32_t *payload,unsigned words,uint32_t *reply=nullptr){
    if (!padA750HfiHealthy()) return -8;
    const int rc=hfiExchange(&caiGovernorHfi,id,payload,words,id==12,id!=12,reply);
    if (!padCountersReady()) return -8;
    if (rc && rc!=-6){
        caiHfiFailed=true;
        IOLog("cai-hfi: stopped id=%u rc=%d\n",id,rc);
    }
    return rc;
}
static bool padGpuVote(unsigned level, uint32_t measuredMBps = 0)
{
    unsigned bandwidth = 0;
    if (!level || level>=caiStockLevels || level>padTopLevel) return false;
    if (ShengGmuPerfVote(level, &bandwidth) != level || !bandwidth) return false;
    // Unlock board473 GMU HFI DDR bandwidth level 9 (16.50 GB/s/ch) at peak OPP
    // and level 8 (14.40 GB/s/ch) at upper-mid OPPs (720-770 MHz) so large
    // 3000x2120 linear/GMEM passes are not DRAM-starved.
    if (level == padTopLevel && padDdrLevels > 9u && bandwidth < 9u) bandwidth = 9u;
    else if (level >= 9u && padDdrLevels > 8u && bandwidth < 8u) bandwidth = 8u;
    uint32_t busVote = bandwidth;
    if (padGpuAverageBwState == 2) {
        if (bandwidth >= padDdrLevels) return false;
        // kgsl_bus uses 25% of IB for a zero/default measurement.
        if (!measuredMBps) measuredMBps = uint32_t(uint64_t(padGpuDdrKbps[bandwidth]) * 25 / 100000);
        const uint32_t quantized = measuredMBps >= padFullDdrKbps / 1000 ? 0xfffe :
            uint32_t(uint64_t(measuredMBps) * 1000 * 65536 / padFullDdrKbps);
        busVote |= ((quantized ? quantized : 1) << 16) | 0x100;
    }
    const uint32_t vote[] = {1, level, busVote};
    const int rc=caiHfiVote(30,vote,3);
    if (rc) {
        // Some firmware acknowledges the feature query but rejects the AB bits.
        // Retry only a definitive NAK with a plain peak vote. Deactivate the
        // optional meter even if the plain vote is rejected. Never replay a timeout.
        if (rc!=-6 || padGpuAverageBwState!=2) return false;
        padGpuAverageBwState=3;
        __atomic_add_fetch(&padBusVoteFailures,1u,__ATOMIC_RELAXED);
        const uint32_t basic[]={1,level,bandwidth};
        if (caiHfiVote(30,basic,3)) return false;
    }
    __atomic_store_n(&native_gpu_dcvs[1],level,__ATOMIC_RELEASE);
    native_gpu_dcvs[2] = native_gpu_dcvs[2] + 1;
    return true;
}

static bool padReadBusy(uint32_t &ticks)
{
    if (!padCounterLock) return false;
    const auto flags = IOSimpleLockLockDisableInterrupt(padCounterLock);
    const bool ok = padA750HfiLocked() &&
                    !ringRead(nullptr,padBusyLow,&ticks) && ticks!=0xdeadbeef;
    IOSimpleLockUnlockEnableInterrupt(padCounterLock,flags);
    return ok;
}

static void padGovernA750()
{
    auto thermal = mapMmio(padGpuThermalBase,0x100,nullptr);
    int temperature = 0;
    if (!thermal) {
        __atomic_store_n(&padDcvsState, 5u, __ATOMIC_RELAXED);
        return;
    }
    // TSENS may start converting after GX becomes available. Keep the boot
    // vote until all eight stock zones have supplied valid temperatures.
    for (unsigned delayMs = 32; !padGpuTemperature(thermal->getVirtualAddress(), temperature);) {
        IOSleep(delayMs);
        if (delayMs < 1024) delayMs *= 2;
    }
    __atomic_store_n(&padDcvsState, 2u, __ATOMIC_RELAXED);
    uint32_t previous=0;
    if (!padReadBusy(previous)) return;
    uint64_t previousTime = mach_absolute_time(), quiet = 0, window = 0, busyWindow = 0;
    uint64_t stepCooldownNs = 0;
    constexpr unsigned kRingCap = 32u;
    uint64_t ringBusy[kRingCap] = {}, ringNs[kRingCap] = {};
    uint32_t ringOver8[kRingCap] = {};
    uint32_t ringFenceMiss[kRingCap] = {};
    uint32_t ringBeforeMiss[kRingCap] = {};
    uint32_t ringLatches[kRingCap] = {};
    uint32_t prevOver8 = native_adreno_job_time[2];
    uint32_t prevBeforeMiss = __atomic_load_n(&opd2404_display_cadence[6], __ATOMIC_RELAXED);
    uint32_t prevFenceMiss = __atomic_load_n(&opd2404_display_cadence[7], __ATOMIC_RELAXED);
    uint32_t prevLatches = __atomic_load_n(&opd2404_direct_latches, __ATOMIC_RELAXED);
    uint64_t lastSwapAbs = 0, uiAnimHoldUntil = 0, uiAnimHoldAbs = 0;
    nanoseconds_to_absolutetime(160000000ull, &uiAnimHoldAbs);
    unsigned ringIdx = 0;
    uint64_t residency[padTopLevel + 1] = {};
    bool cooling = false;
    unsigned thermalCap = padTopLevel;
    uint64_t thermalHotNs = 0;
    uint64_t thermalCoolNs = 0;
    uint64_t thermalTrendNs = 0;
    int thermalRefTemp = 0;
    unsigned cpuYieldCap = padTopLevel;
    unsigned cpuYieldWarm = 0;
    uint64_t cpuYieldHotNs = 0;
    uint64_t cpuYieldCoolNs = 0;
    unsigned level = 1;
    unsigned ceiling = 4, extended = 0, average = 0;
    PE_get_default("opd2404-gpu-stock-dvfs", &extended, sizeof(extended));
    PE_get_default("opd2404-gpu-average-bw", &average, sizeof(average));
    native_gpu_dcvs[0] = 1;
    __atomic_store_n(&padDcvsState, 3u, __ATOMIC_RELAXED);
    PadGpuIdle idle{}, standby{};
    bool parked = false;
    unsigned transitions = 0;
    bool eligible = false;
    PadGpuBusMeter meter{};
    CaiGpuDemand demand{};
    uint32_t lastMeasured = 0;
    unsigned consecutiveVoteFails = 0;
    uint64_t fullBusyNs = 0;
    for (;;) {
        const bool armed = eligible && __atomic_load_n(&opd2404_gpu_display_wake, __ATOMIC_RELAXED);
        const bool asleep = opd2404_gop_asleep();
        const bool launch = extended && !cooling && caiGpuRecentEdge(previousTime);
        const unsigned interval = idle.interval(asleep, extended, armed, demand.active || launch, level);
        padWaitForDisplayDemand(eligible || (asleep && level == 1u && !cooling), interval, previousTime);
        uint32_t ticks = 0;
        if (!padReadBusy(ticks)) break;
        const uint64_t firstHint = __atomic_exchange_n(&padPendingDisplayWait, uint64_t(0), __ATOMIC_ACQ_REL);
        const uint64_t submitWake = __atomic_exchange_n(&padPendingSubmitWake, uint64_t(0), __ATOMIC_ACQ_REL);
        const uint32_t control = __atomic_exchange_n(&padPendingControl, 0u, __ATOMIC_ACQ_REL);
        const uint64_t now = mach_absolute_time();
        uint64_t ns = 0;
        absolutetime_to_nanoseconds(now - previousTime, &ns);
        const uint64_t busyNs = uint64_t(uint32_t(ticks - previous)) * 625 / 12;
        previous = ticks;
        previousTime = now;
        // Drop to the stock floor on a missing sensor or an anomalous counter.
        const bool validBusy = ns && ns <= 1000000000 && busyNs <= ns + 1000000;
        const bool observed = validBusy && padGpuTemperature(thermal->getVirtualAddress(), temperature);
        // Match stock OPD2404 Android step_wise thermal governor on thermal_zone41..48:
        // - Stock 95.0 C trip (`padGpuTrip`) steps ceiling down 1 OPP level per 150 ms
        //   (903 -> 834 -> 770 -> 720 -> ... MHz) while preserving active DRAM BW voting,
        //   instead of bang-bang slamming to 231 MHz / 534 MB/s and oscillating back to the qualified table maximum.
        // - Emergency hard cutoff on missing sensor or >= 105.0 C (still 10 C below 115 C HW crit).
        constexpr int coolingTemperature = padGpuTrip;
        constexpr int resumeTemperature = coolingTemperature - padGpuHysteresis;
        constexpr int emergencyTemperature = padGpuTrip + 100;
        if (!validBusy) __atomic_fetch_add(&padInvalidBusySamples, 1u, __ATOMIC_RELAXED);
        else if (!observed) __atomic_fetch_add(&padInvalidSensors, 1u, __ATOMIC_RELAXED);
        else if (temperature >= coolingTemperature)
            __atomic_fetch_add(&padHotSamples, 1u, __ATOMIC_RELAXED);
        if (!observed || temperature >= emergencyTemperature) {
            cooling = true;
            thermalCap = 1u;
            thermalHotNs = 0;
            thermalCoolNs = 0;
            thermalTrendNs = 0;
            thermalRefTemp = temperature;
            cpuYieldCap = ceiling;
            cpuYieldHotNs = 0;
            cpuYieldCoolNs = 0;
        } else {
            if (cooling && temperature <= resumeTemperature) {
                cooling = false;
                thermalCap = ceiling >= 2u ? ceiling - 1u : 1u;
                thermalHotNs = 0;
                thermalCoolNs = 0;
                thermalTrendNs = 0;
                thermalRefTemp = temperature;
            }
            if (!cooling && extended) {
                if (thermalRefTemp == 0) thermalRefTemp = temperature;
                if (temperature >= coolingTemperature) {
                    __atomic_fetch_add(&padCoolingSamples, 1u, __ATOMIC_RELAXED);
                    thermalCoolNs = 0;
                    // Match stock OPD2404 Android gov_step_wise.c trend-aware control on
                    // tj_cfg = 95.0 C / hysteresis = 5.0 C:
                    // - First step from ceiling drops 1 OPP after 24 ms sustained >= 95.0 C.
                    // - Subsequent steps ONLY drop 1 OPP per 150 ms (100 ms if >= 98.0 C) when
                    //   temperature is rising or flat (>= thermalRefTemp). If temperature is
                    //   actively dropping while >= 95.0 C, HOLD thermalCap instead of slamming
                    //   down to 578 MHz on transient hot-spot spikes.
                    if (thermalCap >= ceiling) {
                        thermalHotNs += ns;
                        if (thermalHotNs >= 24000000ull) {
                            if (thermalCap > 1u) --thermalCap;
                            thermalHotNs = 0;
                            thermalTrendNs = 0;
                            thermalRefTemp = temperature;
                        }
                    } else if (temperature >= thermalRefTemp) {
                        thermalHotNs += ns;
                        thermalTrendNs = 0;
                        const uint64_t downWindow =
                            (temperature >= coolingTemperature + 30) ? 100000000ull : 150000000ull;
                        if (thermalHotNs >= downWindow) {
                            if (thermalCap > 1u) --thermalCap;
                            thermalHotNs = 0;
                            thermalRefTemp = temperature;
                        }
                    } else {
                        // Actively cooling while still >= 95.0 C: hold current OPP cap.
                        thermalHotNs = 0;
                        thermalTrendNs += ns;
                        if (thermalTrendNs >= 150000000ull) {
                            thermalRefTemp = temperature;
                            thermalTrendNs = 0;
                        }
                    }
                } else if (temperature <= resumeTemperature) {
                    // Below stock 5.0 C hysteresis (<= 90.0 C): release thermal ceiling fully.
                    thermalHotNs = 0;
                    thermalCoolNs = 0;
                    thermalTrendNs = 0;
                    thermalRefTemp = temperature;
                    thermalCap = ceiling;
                } else {
                    // 90.1..94.9 C: below trip. Match Android step_wise recovery by stepping
                    // UP +1 OPP every 100 ms when <= 94.0 C or actively dropping (< thermalRefTemp),
                    // tracking stock Android's 903 <-> 834 <-> 770 MHz equilibrium at 93.4-94.6 C.
                    thermalHotNs = 0;
                    thermalTrendNs += ns;
                    if (temperature <= coolingTemperature - 10 || temperature < thermalRefTemp) {
                        thermalCoolNs += ns;
                        if (thermalCap < ceiling && thermalCoolNs >= 100000000ull) {
                            ++thermalCap;
                            thermalCoolNs = 0;
                            thermalTrendNs = 0;
                            thermalRefTemp = temperature;
                        }
                    } else {
                        thermalCoolNs = 0;
                    }
                    if (thermalTrendNs >= 100000000ull) {
                        thermalRefTemp = temperature;
                        thermalTrendNs = 0;
                    }
                    if (thermalCap > ceiling) thermalCap = ceiling;
                }
            }
        }
        const uint64_t busy = observed ? (busyNs < ns ? busyNs : ns) : 0;
        const unsigned percent = observed ? unsigned(busy * 100 / ns) : 0;
        // True ~64 ms time-windowed rolling average (matching Android KGSL msm-adreno-tz)
        // across up to 32 ticks so early display wakes (~2-4 ms) cannot shrink the window
        // down to a single 60 FPS busy burst and falsely pin the qualified table maximum at 40% real load!
        const uint32_t curOver8 = native_adreno_job_time[2];
        const uint32_t over8Delta = uint32_t(curOver8 - prevOver8);
        prevOver8 = curOver8;
        const uint32_t curBeforeMiss = __atomic_load_n(&opd2404_display_cadence[6], __ATOMIC_RELAXED);
        const uint32_t beforeMissDelta = uint32_t(curBeforeMiss - prevBeforeMiss);
        prevBeforeMiss = curBeforeMiss;
        const uint32_t curFenceMiss = __atomic_load_n(&opd2404_display_cadence[7], __ATOMIC_RELAXED);
        const uint32_t fenceMissDelta = uint32_t(curFenceMiss - prevFenceMiss);
        prevFenceMiss = curFenceMiss;
        const uint32_t curLatches = __atomic_load_n(&opd2404_direct_latches, __ATOMIC_RELAXED);
        const uint32_t latchDelta = uint32_t(curLatches - prevLatches);
        prevLatches = curLatches;
        static uint32_t prevGpuTouches = 0u;
        const uint32_t curGpuTouches = &native_hid_input_events
            ? __atomic_load_n(&native_hid_input_events[6], __ATOMIC_RELAXED) : prevGpuTouches;
        const bool gpuTouchDelta = ((curGpuTouches != prevGpuTouches) &&
            __atomic_load_n(&native_touch_contacts, __ATOMIC_RELAXED) != 0u) ||
            padInputDemand(control, submitWake != 0, firstHint != 0, now);
        prevGpuTouches = curGpuTouches;
        if (latchDelta) lastSwapAbs = now;
        if (observed) {
            ringBusy[ringIdx] = busy;
            ringNs[ringIdx] = ns;
            ringOver8[ringIdx] = over8Delta;
            ringFenceMiss[ringIdx] = fenceMissDelta;
            ringBeforeMiss[ringIdx] = beforeMissDelta;
            ringLatches[ringIdx] = latchDelta;
            ringIdx = (ringIdx + 1u) & (kRingCap - 1u);
            stepCooldownNs += ns;
        }
        uint64_t sumBusy = 0, sumNs = 0;
        uint32_t sumOver8 = 0, sumFenceMiss = 0, sumBeforeMiss = 0, sumLatches = 0;
        for (unsigned r = 0; r < kRingCap; ++r) {
            const unsigned idx = (ringIdx - 1u - r) & (kRingCap - 1u);
            if (!ringNs[idx]) break;
            sumBusy += ringBusy[idx];
            sumNs += ringNs[idx];
            sumOver8 += ringOver8[idx];
            sumFenceMiss += ringFenceMiss[idx];
            sumBeforeMiss += ringBeforeMiss[idx];
            sumLatches += ringLatches[idx];
            if (sumNs >= 64000000ull) break;
        }
        const unsigned avgPct = (observed && sumNs) ? unsigned(sumBusy * 100 / sumNs) : percent;
        if (observed && percent >= 92) fullBusyNs += ns;
        else fullBusyNs = 0;
        __atomic_store_n(&opd2404_gpu_busy_pct, avgPct, __ATOMIC_RELAXED);
        if (extended && observed && !cooling && ceiling<padTopLevel) ceiling=padTopLevel;
        if (extended && average==1 && !padGpuAverageBwState && observed && !cooling) {
            const uint32_t query[]={122,0};
            uint32_t capability=0;
            const int rc=caiHfiVote(12,query,2,&capability);
            padGpuAverageBwState=(!rc && capability==1)?2:1;
        }
        const uint64_t wait = __atomic_load_n(&padLastDisplayWait, __ATOMIC_RELAXED);
        uint64_t ageNs = UINT64_MAX;
        if (wait && now >= wait) absolutetime_to_nanoseconds(now - wait, &ageNs);
        uint64_t swapAgeNs = UINT64_MAX;
        if (lastSwapAbs && now >= lastSwapAbs) absolutetime_to_nanoseconds(now - lastSwapAbs, &swapAgeNs);
        // Track active display swap cadence (opd2404_direct_latches) in addition to fence waits
        // so 120 Hz UI animations with UntilFenceReady==0 (e.g. Finder Genie, WindowMove_Opaque,
        // Sheet, SmoothScroll) never lose displayBound and sawtooth down to 231-578 MHz.
        const unsigned instantPct = percent > avgPct ? percent : avgPct;
        const bool activeDisplaySwaps = (swapAgeNs <= 300000000ull) && (sumLatches >= 2u);
        const bool highRateAnim = activeDisplaySwaps && (sumLatches >= 4u);
        const bool displayBound = extended && ceiling == padTopLevel && observed &&
            (avgPct >= 3 || percent >= 12 || fenceMissDelta >= 1u || beforeMissDelta >= 1u) &&
            (ageNs <= 300000000ull || activeDisplaySwaps);
        const bool gpuLoadedForBoost = (avgPct >= 42u);
        const bool uiAnimNeedsBoost = highRateAnim && (avgPct >= 6u || percent >= 10u);
        const bool highRefreshPanel = (__atomic_load_n(&opd2404_panel_active_hz, __ATOMIC_RELAXED) >= 90);
        if (displayBound &&
            (((gpuLoadedForBoost || uiAnimNeedsBoost || (highRefreshPanel && activeDisplaySwaps)) &&
              (fenceMissDelta >= 1u || (highRefreshPanel && (over8Delta >= 1u || beforeMissDelta >= 1u)))) ||
             (highRateAnim && beforeMissDelta >= 1u && (avgPct >= 6u || percent >= 10u)))) {
            uiAnimHoldUntil = now + uiAnimHoldAbs;
        }
        const bool uiAnimBoostActive = displayBound && (now < uiAnimHoldUntil) &&
            (avgPct >= 38u || activeDisplaySwaps);
        const unsigned lightFloor = (extended && ceiling == padTopLevel) ? 2u : 1u;
        // An isolated status redraw should not cycle through levels 6, 4
        // and 1. Preserve cold starts, real animation and pending fences.
        const bool lightRedraw = submitWake && !firstHint && !gpuTouchDelta &&
            !activeDisplaySwaps && swapAgeNs <= 130000000ull && !sumFenceMiss &&
            !sumOver8 && avgPct < 6u && percent < 25u;
        const unsigned wakeLvl = lightRedraw && ceiling >= 3u ? 3u :
            caiGpuWakeLevel(gpuTouchDelta, activeDisplaySwaps, avgPct, temperature, ceiling);
        const unsigned beforeTarget = (sumOver8 || avgPct >= 42u) ? 9u : 7u;
        unsigned target = level;
        if (cooling) {
            target = 1;
            quiet = 0;
        } else if ((avgPct >= 92 && sumNs >= 48000000ull) || (fullBusyNs >= 24000000ull && avgPct >= 55u)) {
            // Saturated heavy GPU load (Cyberpunk / 3DMark / Geekbench / llama): full the qualified table maximum
            // within 24 ms without letting 2-ms early-wake loading bursts blast to the qualified table maximum.
            target = ceiling;
            quiet = 0;
            stepCooldownNs = 0;
        } else if (displayBound && (fenceMissDelta >= 1u || sumFenceMiss >= 1u)) {
            // DPU missed 120 Hz VSync waiting on a GPU producer fence:
            // - For genuine 120 Hz UI animations (`highRateAnim`: >= 4 latches/64ms) even at
            //   10-25% GPU utilization (Mission Control, Genie, Settings), boost to 629-720 MHz
            //   so GPU finishes well inside the remaining post-CPU frame budget.
            // - For low-rate 20-60 FPS 3D loading screens (`!gpuLoadedForBoost && !highRateAnim`),
            //   keep the Android-like 366 MHz (lvl 3) cap to prevent thermal pre-heat.
            // v520: Never trap cold-start touch/app-launch 120 Hz frames at 336 MHz (lvl 3)!
            const bool uiHeavyAnim = highRateAnim || gpuTouchDelta || (submitWake != 0) ||
                (highRefreshPanel && activeDisplaySwaps) ||
                (activeDisplaySwaps && (sumOver8 >= 1u || over8Delta >= 1u || avgPct >= 15u));
            if (!gpuLoadedForBoost && !uiHeavyAnim) {
                const unsigned lightMissCap = ceiling >= 3u ? 3u : ceiling;
                if (level < lightMissCap) {
                    target = lightMissCap;
                    stepCooldownNs = 0;
                }
            } else if (!gpuLoadedForBoost && uiHeavyAnim) {
                const unsigned uiTarget = (sumOver8 >= 2u || sumFenceMiss >= 2u) ? ceiling
                    : ((sumOver8 && ceiling >= 10u) ? 10u : (ceiling >= 8u ? 8u : ceiling));
                if (level < uiTarget) {
                    target = uiTarget;
                    stepCooldownNs = 0;
                }
            } else if (fenceMissDelta >= 1u) {
                const unsigned bump = (level < 8u && ceiling >= 8u)
                    ? 8u
                    : ((sumFenceMiss >= 2u) ? ceiling : (level + 2u <= ceiling ? level + 2u : ceiling));
                target = bump > level ? bump : level;
                stepCooldownNs = 0;
            } else if (level < 8u && ceiling >= 8u) {
                target = 8u;
                stepCooldownNs = 0;
            } else if (level < ceiling && stepCooldownNs >= 24000000ull && sumFenceMiss >= 2u) {
                target = level + 1u <= ceiling ? level + 1u : ceiling;
                stepCooldownNs = 0;
            }
            quiet = 0;
        } else if (displayBound && over8Delta >= 1u && (gpuLoadedForBoost || activeDisplaySwaps) && level < ceiling) {
            // A >8 ms GPU job just completed while display is actively animating or loaded:
            // jump to ceiling (the qualified table maximum) on sustained >8 ms frames or >=62% busy, or 770 MHz (lvl 10)
            // on the first >8 ms 3000x2120 UI animation frame (e.g. Finder Zoom / Mission Control).
            const unsigned over8Target = (avgPct >= 62u || sumOver8 >= 2u)
                ? ceiling
                : (ceiling >= 10u ? 10u : ceiling);
            if (level < over8Target) {
                target = over8Target;
                stepCooldownNs = 0;
            }
            quiet = 0;
        } else if (displayBound && beforeMissDelta >= 1u &&
                   (avgPct >= 38u || (activeDisplaySwaps && (avgPct >= 6u || sumOver8 >= 1u))) &&
                   level < beforeTarget && ceiling >= beforeTarget) {
            // A late CPU submission by itself is weak evidence of GPU pressure.
            target = beforeTarget;
            stepCooldownNs = 0;
            quiet = 0;
        } else if (((gpuTouchDelta && (level <= 6u || gpuLoadedForBoost)) ||
                    (submitWake && (activeDisplaySwaps || avgPct >= 30u || level <= 3u))) &&
                   extended && observed && temperature < 880 && level < wakeLvl) {
            // A wake can only raise the vote. Once satisfied, allow the
            // utilization and decay paths to run even during a continuous drag.
            if (gpuTouchDelta && displayBound) uiAnimHoldUntil = now + uiAnimHoldAbs;
            target = wakeLvl;
            stepCooldownNs = 0;
            quiet = 0;
        } else if (displayBound && level < 6u && ceiling >= 6u && (avgPct >= 38u || (highRateAnim && avgPct >= 10u))) {
            // Cold-start 120 Hz animation burst waking from idle: step directly to efficient
            // 578 MHz (lvl 6); heavier load ramps smoothly to 680-the qualified table maximum via busy thresholds.
            target = 6u;
            stepCooldownNs = 0;
            quiet = 0;
        } else if (avgPct >= 86 || (displayBound && gpuLoadedForBoost && instantPct >= 82)) {
            // Approaching frame budget: step up smoothly (+2 levels) with hysteresis.
            const uint64_t minCool = displayBound ? 24000000ull : 48000000ull;
            if (stepCooldownNs >= minCool || level <= 5u) {
                target = level + 2 <= ceiling ? level + 2 : ceiling;
                stepCooldownNs = 0;
            }
            quiet = 0;
        } else if (avgPct >= 78 || (displayBound && gpuLoadedForBoost && (instantPct >= 68 ||
                                    (sumOver8 >= 2u && instantPct >= 52 && level < 6u)))) {
            // Target the 58..68% GPU efficiency sweet-spot while eliminating 231->578 MHz ramp lag
            // on bursty 120 Hz UI/Maps frames.
            if (displayBound && level < 6u && ceiling >= 6u) {
                target = 6u;
                stepCooldownNs = 0;
            } else {
                const uint64_t minCool = (instantPct >= 68) ? 32000000ull : 64000000ull;
                if (stepCooldownNs >= minCool || level <= 2u) {
                    target = level + 1 <= ceiling ? level + 1 : ceiling;
                    stepCooldownNs = 0;
                }
            }
            quiet = 0;
        } else if (displayBound && sumOver8 >= 1u && avgPct >= 38u && level <= 6u) {
            // Hold >= 578 MHz (lvl 6) whenever display is actively waiting on >8 ms 60 FPS frames
            // so GPU never dips to 500 MHz and misses 60 Hz VSync.
            if (level < 6u && ceiling >= 6u) {
                target = 6u;
                stepCooldownNs = 0;
            }
            quiet = 0;
        } else if (lightRedraw && level == 3u) {
            quiet = 0;
        } else if (avgPct < 3 && percent < 10 && !uiAnimBoostActive) {
            // Absent work, release the high clocks before a 10 Hz status redraw.
            quiet += ns;
            if (level > 4u && ceiling >= 4u && quiet >= 72000000ull) {
                target = 4u;
                quiet = 0;
            } else if (level <= 4u && quiet >= 96000000ull) {
                target = 1;
                quiet = 0;
            }
        } else if (avgPct < (displayBound ? 58u : 66u)) {
            // While display is actively compositing (displayBound), keep GPU in the cool
            // 500-680 MHz efficiency band proportional to actual load rather than pinning
            // 770-the qualified table maximum during light desktop scrolling.
            const unsigned uiFloor = uiAnimBoostActive
                ? ((avgPct >= 45u && ceiling >= 10u) ? 10u
                    : (sumOver8 && ceiling >= 9u) ? 9u
                    : (avgPct >= 30u && ceiling >= 8u) ? 8u
                    : (ceiling >= 6u ? 6u : ceiling))
                : ((highRateAnim && avgPct >= 10u && ceiling >= 6u)
                    ? 6u
                    : ((sumOver8 >= 1u && avgPct >= 38u && ceiling >= 6u)
                        ? 6u
                        : ((avgPct >= 36u && ceiling >= 5u)
                            ? 5u
                            : (((avgPct >= 24u || percent >= 40u) && ceiling >= 3u) ? 3u : lightFloor))));
            const unsigned floorLvl = displayBound ? uiFloor : 1u;
            const uint64_t downHoldNs = displayBound
                ? ((avgPct < 32u && !sumOver8) ? 40000000ull : 120000000ull)
                : 100000000ull;
            if (level < floorLvl) {
                target = floorLvl;
                quiet = 0;
                stepCooldownNs = 0;
            } else if (level > floorLvl) {
                quiet += ns;
                if (quiet >= downHoldNs) {
                    target = level - 1;
                    quiet = 0;
                }
            } else {
                quiet = 0;
            }
        } else {
            // Efficiency sweet-spot 66..76% (non-displayBound 66..82%): hold clock rock-solid.
            if (displayBound && level < lightFloor) {
                target = lightFloor;
                stepCooldownNs = 0;
            }
            quiet = 0;
        }
        const unsigned interactiveFloor=demand.update(
            extended && observed && !cooling && temperature<resumeTemperature,
            submitWake!=0, firstHint!=0, latchDelta, sumFenceMiss,
            now,swapAgeNs,ceiling,avgPct);
        if (interactiveFloor) {
            if (target<interactiveFloor) {
                target=interactiveFloor;
                quiet=0;
            }
        }
        // Match bound stock OPD2404 FDT thermal_zone41..48 (tj_cfg = 95.0 C, no pre-trip):
        // - Strictly honor step_wise thermalCap governed at stock 95.0 C (`padGpuTrip`).
        unsigned activeCap = ceiling;
        if (cooling) {
            cpuYieldCap = ceiling;
            cpuYieldHotNs = 0;
            cpuYieldCoolNs = 0;
            activeCap = 1u;
            __atomic_fetch_add(&padCoolingSamples, 1u, __ATOMIC_RELAXED);
        } else if (extended && observed) {
            // CPU-thermal-aware GPU yielding (within stock the qualified table maximum / 95 C limits):
            // Only engage once BOTH the GPU die is warm (>= 70 C) AND CPU is thermally constrained
            // (>= 92 C on d0..d3/cpuss) AND the GPU is actively running but not saturated
            // (25% <= avgPct < 75%), stepping 903 -> 834 -> 770 MHz (lvl 12..10) at 400 ms/step.
            // Immediately resets to `ceiling` on cold loads, idle/loading transitions (< 20%), or
            // >= 88%-saturated GPU workloads (3DMark/Geekbench/llama-bench).
            const unsigned cpuYieldFloor = ceiling >= 10u ? 10u : ceiling;
            if (cpuYieldCap > ceiling) cpuYieldCap = ceiling;
            int32_t maxCpuMc = 0;
            if (cpuYieldCap == ceiling && !cpuYieldHotNs) cpuYieldWarm = 0;
            unsigned validGroups = 0;
            for (unsigned ti = 0; ti < 5u; ++ti) {
                const int32_t tmc = __atomic_load_n(&opd2404_thermal_now[ti], __ATOMIC_ACQUIRE);
                if (tmc <= 0 || tmc >= 150000) continue;
                if (tmc > maxCpuMc) maxCpuMc = tmc;
                validGroups |= 1u << ti;
                if (tmc > 89000) cpuYieldWarm |= 1u << ti;
                else cpuYieldWarm &= ~(1u << ti);
            }
            const bool canCoolCpu = validGroups && !(cpuYieldWarm & ~validGroups);
            if (temperature >= 780 && maxCpuMc >= 93500 && avgPct >= 25u && avgPct < 72u) {
                cpuYieldHotNs += ns;
                cpuYieldCoolNs = 0;
                if (cpuYieldHotNs >= 400000000ull) {
                    if (cpuYieldCap > cpuYieldFloor) --cpuYieldCap;
                    cpuYieldHotNs = 0;
                }
            } else if ((canCoolCpu && maxCpuMc <= 89000) || avgPct >= 88u || avgPct < 20u || temperature <= 720) {
                cpuYieldCap = ceiling;
                cpuYieldHotNs = 0;
                cpuYieldCoolNs = 0;
            } else if ((canCoolCpu && maxCpuMc <= 91000) || avgPct >= 82u || temperature <= 750) {
                cpuYieldCoolNs += ns;
                cpuYieldHotNs = 0;
                if (cpuYieldCoolNs >= 250000000ull) {
                    if (cpuYieldCap < ceiling) ++cpuYieldCap;
                    cpuYieldCoolNs = 0;
                }
            } else {
                cpuYieldHotNs = 0;
                cpuYieldCoolNs = 0;
            }
            unsigned effCap = thermalCap < ceiling ? thermalCap : ceiling;
            if (cpuYieldCap < effCap) effCap = cpuYieldCap;
            activeCap = effCap;
            if (target > effCap) {
                target = effCap;
                __atomic_fetch_add(&padWarmLimitSamples, 1u, __ATOMIC_RELAXED);
            }
        }
        if (!cooling && observed) {
            const int minLvl = __atomic_load_n(&opd2404_gpu_min_level, __ATOMIC_RELAXED);
            const int maxLvl = __atomic_load_n(&opd2404_gpu_max_level, __ATOMIC_RELAXED);
            if (maxLvl >= 1 && unsigned(maxLvl) < activeCap) activeCap = unsigned(maxLvl);
            if (minLvl >= 1 && unsigned(minLvl) <= ceiling && target < unsigned(minLvl)) target = unsigned(minLvl);
            if (maxLvl >= 1 && unsigned(maxLvl) <= ceiling && target > unsigned(maxLvl)) target = unsigned(maxLvl);
        }
        // The existing manual floor must obey all thermal and CPU limits too.
        if (target>activeCap) target=activeCap;
        if (observed) {
            window += ns;
            residency[level] += ns;
            busyWindow += busy;
        }
        if (window >= 10000000000ull) {
            native_gpu_dcvs[4] = uint32_t(100 * busyWindow / window);
            for (unsigned i = 1; i <= padTopLevel; ++i) {
                if (4+i < sizeof(native_gpu_dcvs) / sizeof(native_gpu_dcvs[0]))
                    native_gpu_dcvs[4+i] = uint32_t(100 * residency[i] / window);
                residency[i] = 0;
            }
            window = busyWindow = 0;
        }
        // Count only complete, observed screen-off windows. An awake idle
        // credit or a panel event spanning a wait cannot qualify for parking.
        const bool quietGpu = temperature < 780 && !lastMeasured && !consecutiveVoteFails &&
            !demand.active && !firstHint && !submitWake && !latchDelta && !gpuTouchDelta &&
            !over8Delta && !beforeMissDelta && !fenceMissDelta &&
            !__atomic_load_n(&native_touch_contacts, __ATOMIC_RELAXED);
        const bool stillAsleep = opd2404_gop_asleep();
        standby.account(ns, busyNs, avgPct, asleep && stillAsleep && !control && quietGpu &&
            extended && observed && !cooling && level == 1u && target == 1u);
        const bool park = standby.quietNs >= 192000000ull;
        const bool measuredBw = __atomic_load_n(&opd2404_gpu_measured_bw,__ATOMIC_RELAXED);
        const uint64_t startBefore=meter.start;
        const unsigned priorMBps=meter.valid ? meter.mbps : 0;
        if (padGpuAverageBwState == 2) {
            if (park || !measuredBw)
                meter.update(PadGpuBusMeter::park,now,false);
            else if ((observed && !cooling) || padBusMeterState == 1)
                meter.update(PadGpuBusMeter::run,now,demand.active);
        } else if (padGpuAverageBwState == 3) {
            meter.update(PadGpuBusMeter::stop,now,false);
        }
        const bool suspended = park && measuredBw && padGpuAverageBwState == 2 && !padBusMeterState;
        if (suspended != parked) {
            parked = suspended;
            if (++transitions <= 8u || !(transitions & (transitions - 1u)))
                UNIXNU_FIX_LOG("Stage-1","Power","GPU standby_parked=%u level=%u meter=%u seq=%u",
                    unsigned(parked),level,padBusMeterState,transitions);
        }
        // Keep GBIF measured average-BW voting active throughout the non-cooling warm band;
        // zeroing it above resumeTemperature starved GMU AB down to 534-1518 MB/s against 16 GB/s load.
        uint32_t measured = meter.valid && observed && !cooling && measuredBw ? meter.mbps : 0;
        // Bridge a short producer/consumer gap with one adjacent real GBIF
        // window. Never infer bandwidth from clocks, or replay invalid samples.
        if (demand.active && meter.valid && observed && !cooling && measuredBw) {
            if (startBefore!=meter.start) {
                uint64_t elapsed=0;
                absolutetime_to_nanoseconds(now-startBefore,&elapsed);
                demand.previousMBps=elapsed<=28000000u ? priorMBps : 0u;
            }
            if (demand.previousMBps>measured) {
                measured=demand.previousMBps;
            }
        } else demand.previousMBps=0;
        if (level != target || measured != lastMeasured) {
            bool accepted = padGpuVote(target, measured);
            if (!accepted && measured) {
                __atomic_add_fetch(&padBusVoteFailures, 1u, __ATOMIC_RELAXED);
                meter.update(padA750HfiHealthy() ? PadGpuBusMeter::stop : PadGpuBusMeter::abandon,now,false);
                measured = 0;
                if (padA750HfiHealthy()) accepted = padGpuVote(target);
            }
            if (padGpuAverageBwState == 3) {
                meter.update(PadGpuBusMeter::stop,now,false);
                measured = 0; // The plain vote on AB rejection carries no measurement.
            }
            if (!accepted) {
                native_gpu_dcvs[3] = native_gpu_dcvs[3] + 1;
                if (!padA750HfiHealthy() || ++consecutiveVoteFails >= 8u) break;
            } else {
                consecutiveVoteFails = 0;
                lastMeasured = measured;
                level = target;
            }
        }
        // Arm early display-fence wakeup from idle/desktop clocks (level <= 6)
        // OR whenever a recent VSync fence miss or >8 ms job occurred below ceiling so 120 Hz
        // animations wake immediately without causing an early-wake storm during steady 60 FPS gaming.
        eligible = extended && observed && !cooling && temperature < resumeTemperature &&
                   ceiling == padTopLevel && level < activeCap &&
                   (level <= 6u || caiGpuRecentEdge(now) ||
                    fenceMissDelta >= 1u || sumFenceMiss >= 1u || over8Delta >= 1u ||
                    highRateAnim || uiAnimBoostActive ||
                    ((beforeMissDelta >= 1u || sumBeforeMiss >= 1u) &&
                     (avgPct >= 10u || percent >= 18u)));
        idle.account(ns, busyNs, avgPct, eligible && !asleep && !stillAsleep &&
                     !control && quietGpu && level == 1u && !lastMeasured && !consecutiveVoteFails);
    }

    const bool healthy = padA750HfiHealthy();
    meter.update(healthy ? PadGpuBusMeter::park : PadGpuBusMeter::abandon,0,false);
    if (healthy) {
        if (level > 1 || lastMeasured) (void)padGpuVote(1);
    }
    native_gpu_dcvs[0] = 0;
    __atomic_store_n(&padDcvsState, 4u, __ATOMIC_RELAXED);
}

static void padA750DcvsWorker(void *, wait_result_t)
{
    padGovernA750();
    __atomic_store_n(&padA750GraphicsReady,0u,__ATOMIC_RELEASE);
    thread_terminate(current_thread());
}

static void padStartA750Dcvs()
{
    unsigned enabled = 1;
    PE_parse_boot_argn("gpu-dcvs", &enabled, sizeof(enabled));
    if (!enabled || !padCounterLock || !caiStockTables || caiStockLevels!=padTopLevel+1 || caiGxAck!=1) return;
    __atomic_store_n(&padDcvsState, 1u, __ATOMIC_RELAXED);
    thread_t thread = THREAD_NULL;
    __atomic_store_n(&padA750GraphicsReady,1u,__ATOMIC_RELEASE);
    if (kernel_thread_start(padA750DcvsWorker, nullptr, &thread) == KERN_SUCCESS) thread_deallocate(thread);
    else {
        __atomic_store_n(&padA750GraphicsReady,0u,__ATOMIC_RELEASE);
        __atomic_store_n(&padDcvsState,6u,__ATOMIC_RELAXED);
    }
}

extern "C" void cai_display_demand() {
    if (__atomic_load_n(&padA750GraphicsReady,__ATOMIC_ACQUIRE)) padSignalDisplayWait();
}
void probeThread(void *, wait_result_t) {
    const unsigned mode = bootArg("gpu-power", 0);
    if (!mode) return;

    // Give early display/storage/SMP bring-up time to settle.
    IOSleep(3000);
    if (!bootArg("cai-dvfs",0) || bootArg("opd2404-cpufreq",4)!=4) sm8650CpuFreqBoost(); // mode 4 belongs to PadCpuFreq
    native_gpu_power_stage = 0x10;

    // 1. Map all required MMIO regions.
    gMaps[GPB_WIN_GCC_GPU]  = mapMmio(GPB_GCC_GPU_PAGE,  GPB_GCC_SIZE,   &gVa[GPB_WIN_GCC_GPU]);
    gMaps[GPB_WIN_GCC_VOTE] = mapMmio(GPB_GCC_VOTE_PAGE, GPB_GCC_SIZE,   &gVa[GPB_WIN_GCC_VOTE]);
    gMaps[GPB_WIN_GPUCC]    = mapMmio(GPB_GPUCC_BASE,    GPB_GPUCC_SIZE, &gVa[GPB_WIN_GPUCC]);
    gMaps[GPB_WIN_SMMU]     = mapMmio(GPB_SMMU_BASE,     kSmmuWindow,    &gVa[GPB_WIN_SMMU]);
    gMaps[GPB_WIN_GPU]      = mapMmio(GPB_GPU_BASE,      kGpuWindow,     &gVa[GPB_WIN_GPU]);
    gRsccMap = mapMmio(kRsccPhys, kRsccSize, &gRsccVa);
    gGmuMap  = mapMmio(kGmuPhys,  kGmuSize,  &gGmuVa);
    gPdcMap  = mapMmio(kPdcPhys,  kPdcSize,  &gPdcVa);

    unsigned have = 0;
    for (unsigned i = 0; i < 5; ++i) if (gVa[i]) have |= (1u << i);
    if (have != 0x1fu || !gRsccVa || !gGmuVa || !gPdcVa) {
        setStatus("gpu=nomap have=%x", have);
        return;
    }

    // 2. Disable AOP GPU ACD before bringing up GMU, then power on GCC AHB + GPUCC CX GDSC + SMMU vote clock.
    if (mode >= 7) gAopAcdRc = sendAopAcdDisable();
    const gpb_io bio = {nullptr, gpbRd, gpbWr, gpbDelay};
    gpb_result r = {};
    gpb_run(&bio, mode >= 3 ? 3 : mode, have, &r);
    {
        char msg[80];
        snprintf(msg, sizeof msg, "CX=%x hw=%x smmu=%x id0=%x id1=%x",
                 r.cx_gdscr, r.cx_hwctrl, r.cc_smmu, r.id0, r.id1);
        logRow(0, msg);
    }
    if (r.smmu != GPB_DONE) {
        setStatus("gpu=cx_fail cx=%x hw=%x smmu=%x", r.cx_gdscr, r.cx_hwctrl, r.cc_smmu);
        return;
    }
    if (mode < 6) { setStatus("gpu=cx_ok"); return; }

    // 3. Turn on GPUCC PLL0/PLL1 + HUB 200 MHz + GMU 260 MHz + GMU branch clocks.
    gpb_gmu_clocks clks = {};
    gpb_gmu_clock_on on = {};
    gpb_read_gmu_clocks(&bio, &r, &clks);
    gpb_gmu_clocks_on(&bio, &r, &clks, &on);
    {
        char msg[80];
        snprintf(msg, sizeof msg, "CLK step=%u fail=%d pll1=%x/%x gmu=%x",
                 on.step, on.failed, on.pll1_mode, on.pll1_opmode, on.cx_gmu);
        logRow(1, msg);
    }
    if (on.failed || on.step < 7) {
        setStatus("gpu=clk_fail step=%u fail=%d", on.step, on.failed);
        return;
    }
    if (mode < 7) { setStatus("gpu=clk_ok"); return; }

    // 4. GMU SMMU bank 2 + SM8650 GMU cold-start + HFI Host Profile.
    struct ggh_io hfi = {};
    int rc = sm8650GmuColdStart(r.id0, r.id2, &hfi);
    if (rc != 0) { setStatus("gpu=gmu_fail rc=%d", rc); return; }
    if (mode < 8) { setStatus("gpu=gmu_ok"); return; }

    // 5. GX power-on via HFI vote + OOB GPU_SET.
    rc = sm8650GxOn(&hfi);
    if (rc != 0) { setStatus("gpu=gx_fail rc=%d", rc); return; }
    if (mode < 9) { setStatus("gpu=gx_ok"); return; }

    // 6. GPU SMMU Context Bank 0 (SID 0/1 on SMR slots 1/2; slot 0 is GMU SID 5).
    if (!NativeAdrenoGpuContextBringup || !NativeAdrenoGpuContextBuffers) {
        setStatus("gpu=nolink_ctx"); return;
    }
    NativeAdrenoGmuContextReport q = {};
    const IOReturn ctx = NativeAdrenoGpuContextBringup(gVa[GPB_WIN_SMMU], kSmmuWindow,
        /*bank*/0, /*asid*/2, /*slot0*/1, /*sid0*/0, /*slot1*/2, /*sid1*/1, nullptr, &q);
    if (ctx != kIOReturnSuccess) {
        setStatus("gpu=ctx_fail step=%u st=%x", q.step, unsigned(ctx));
        return;
    }
    mmioWr32(0x03dc0004u, 0x32bu); // CB0 ACTLR
    mmioWr32(0x03dc0618u, 0u);     // CB0 TLBIALL
    mmioWr32(0x03dc07f0u, 0u);     // CB0 TLBSYNC
    for (unsigned p = 0; p < 1000; ++p) {
        uint32_t st = 0;
        mmioRd32(0x03dc07f4u, &st); // CB0 TLBSTATUS
        if (!(st & 1u)) break;
        IODelay(1);
    }

    if (NativeAdrenoGpuContextBuffers(gGpuBuffers) != kIOReturnSuccess) {
        setStatus("gpu=buf_fail"); return;
    }
    for (unsigned i = 0; i < 5; ++i) {
        IODeviceMemory *m = IODeviceMemory::withRange(gGpuBuffers[i].physical, gGpuBuffers[i].bytes);
        if (m) {
            gGpuMaps[i] = OSSharedPtr<IOMemoryMap>(m->map(kIOMapAnywhere | kIOMapWriteCombineCache), OSNoRetain);
            m->release();
        }
        if (!gGpuMaps[i]) { setStatus("gpu=bufmap_fail i=%u", i); return; }
        gGpuCpu[i] = reinterpret_cast<volatile uint8_t *>(gGpuMaps[i]->getVirtualAddress());
    }

    // 7. Copy SQE (skip 4-byte header) at offset 0 and AQE (skip 4-byte header) at offset 0x20000.
    const uint64_t sqeSize = &native_adreno_sqe_firmware_image_size ? native_adreno_sqe_firmware_image_size : 0;
    const uint64_t aqeSize = &native_adreno_aqe_firmware_image_size ? native_adreno_aqe_firmware_image_size : 0;
    if (sqeSize < 8 || sqeSize - 4 > kAqeOffsetInSqeBuf ||
        aqeSize < 8 || kAqeOffsetInSqeBuf + (aqeSize - 4) > gGpuBuffers[0].bytes) {
        setStatus("gpu=fwsize_fail sqe=%llu aqe=%llu buf=%llu",
                  (unsigned long long)sqeSize, (unsigned long long)aqeSize, (unsigned long long)gGpuBuffers[0].bytes);
        return;
    }
    for (uint64_t i = 4; i < sqeSize; ++i) gGpuCpu[0][i - 4] = native_adreno_sqe_firmware_image[i];
    for (uint64_t i = 4; i < aqeSize; ++i) gGpuCpu[0][kAqeOffsetInSqeBuf + i - 4] = native_adreno_aqe_firmware_image[i];
    __asm__ volatile("dsb sy" ::: "memory");

    // 8. A750 gen7_9_1 register init + powerup reglist.
    if (sm8650GpuHwInit() != 0) { setStatus("gpu=hwinit_fail"); return; }

    // 9. Attach Ring 0, start SQE, run CP_INIT + CP_MEM_WRITE canary.
    const NativeAdrenoRingIo rio{nullptr, ringWrite, ringRead, ringBarrier, nullptr, nullptr};
    const NativeAdrenoRingCache rcache{nullptr, ringPublish, ringAcquire};
    if (&native_adreno_fence_phys) native_adreno_fence_phys = gGpuBuffers[2].physical;
    IOReturn st = gRing.attach(&rio, &rcache, const_cast<uint8_t *>(gGpuCpu[1]), gGpuBuffers[1].bytes,
        gGpuBuffers[1].iova, const_cast<uint8_t *>(gGpuCpu[2]), gGpuBuffers[2].bytes, gGpuBuffers[2].iova);
    if (st != kIOReturnSuccess) { setStatus("gpu=ring_fail st=%x", unsigned(st)); return; }
    gpuWr64(0x00a98, gGpuBuffers[2].iova + 8); // CP_BV_RB_RPTR_ADDR
    gpuWr(0x00808, 1u);                        // CP_SQE_CNTL = 1 (start SQE!)

    buildA750PwrupList();
    const NativeAdrenoCpInitConfig cpCfg{gGpuBuffers[0].iova, gGpuBuffers[3].iova, 1};
    uint32_t fence = 0, seen = 0;
    st = gCpInit.run(&rio, &gRing, &cpCfg, &fence);
    const NativeAdrenoRingClock rclock{nullptr, nowUs, ringIdle};
    if (st != kIOReturnSuccess || gRing.wait(fence, &rclock, 200000, &seen) != 0) {
        setStatus("gpu=cpinit_fail st=%x rbbm=%x irq=%x flt=%x",
                  unsigned(st), gpuRd(0x210), gpuRd(0x201), gpuRd(0x821));
        return;
    }

    // CP_MEM_WRITE canary (0x5e9a750)
    volatile uint32_t *scratch = reinterpret_cast<volatile uint32_t *>(gGpuCpu[4]);
    scratch[0] = 0;
    __asm__ volatile("dsb sy" ::: "memory");
    uint32_t canary[4] = {};
    AdrenoPM4Type7(0x3d, 3, &canary[0]);
    canary[1] = uint32_t(gGpuBuffers[4].iova);
    canary[2] = uint32_t(gGpuBuffers[4].iova >> 32);
    canary[3] = 0x05e9a750u;
    if (gRing.submit(canary, 4, &fence) != kIOReturnSuccess ||
        gRing.wait(fence, &rclock, 200000, &seen) != 0 || scratch[0] != 0x05e9a750u) {
        setStatus("gpu=canary_fail val=%x rbbm=%x", scratch[0], gpuRd(0x210));
        return;
    }
    logRow(6, "CP_INIT + CP_MEM_WRITE canary 0x05e9a750 OK!");

    // 10. ZAP PAS13 + CP_SET_SECURE_MODE 0.
    if (bootArg("gpu-zap", 1) != 0) {
        rc = loadZapAndLeaveSecure();
        if (rc != 0) { setStatus("gpu=zap_fail rc=%d", rc); return; }
    }

    padCounterLock = IOSimpleLockAlloc();
    __atomic_store_n(&caiCounterMode,padCounterLock ? caiEnableCounters() : 0u,__ATOMIC_RELEASE);
    if (!padCounterLock) UNIXNU_FIX_FALLBACK("Stage-1","Power","counters","lock unavailable");
    // 11. Attach GPU SPI IRQ (INTID 332) + CP SMMU aperture + Restart hook + Timer + Submit + publish (ABI v2).
    gPauseUs = bootArg("gpu-pause-us", bootArg("vsync",60)>=120 ? 250 : 1000);
    if (gPauseUs < 50) gPauseUs = 50;
    if (armcpu_spi_attach) {
        uint32_t rb = 0;
        uint64_t router = ~0ULL;
        if (armcpu_spi_attach(kGpuSpiIntid, false, gpuIrqHandler, nullptr, &rb, &router) == kIOReturnSuccess)
            gIrqAttached = true;
    }
    openCpAperture();
    if (native_adreno_set_restart) native_adreno_set_restart(gpuRestart, nullptr);
    static const NativeAdrenoTimeIo kTimerIo = {nullptr, timerRead};
    const IOReturn tSt = gTimer.attach(&kTimerIo, NativeAdrenoTimeCp);
    NativeAdrenoVm *vm = NativeAdrenoGpuContextVm ? NativeAdrenoGpuContextVm() : nullptr;
    gSubmit = new NativeAdrenoSubmit();
    if (!gSubmit || !vm || !native_adreno_publish) {
        setStatus("gpu=pub_nolink"); return;
    }
    caiInitPhases();
    const auto attachStatus = gSubmit->attach(vm, &gRing);
    if (attachStatus) { setStatus("gpu=ring_attach_error st=%x",unsigned(attachStatus)); return; }
    // PadA750Graphics.inc. Reserve 64 start/end pairs in the dedicated fence page.
    const bool stamped=!tSt && gGpuBuffers[2].bytes>=512u+64u*16u;
    if (stamped) gRing.setTimeline(true);
    if (&native_adreno_wc_enabled) native_adreno_wc_enabled = bootArg("gpu-wc", 1) ? 1u : 0u;
    // Explicit cache maintenance and v472 WC until both directions pass.
    native_adreno_io_coherent=0;
    native_adreno_owned_coherent=0;
    const IOReturn coherence=bootArg("gpu-coherent",1)?padSelectGpuCoherence(rclock,vm):kIOReturnSuccess;
    const auto stage=__atomic_load_n(&padCoherenceStage,__ATOMIC_ACQUIRE);
    IOLog("cai-cache: stage=%u status=%x nc=%u/%u/%u wb=%u/%u/%u import=%u/%u\n",stage,unsigned(coherence),
          padCoherenceCounts[0][0],padCoherenceCounts[0][1],padCoherenceCounts[0][2],
          padCoherenceCounts[1][0],padCoherenceCounts[1][1],padCoherenceCounts[1][2],
          opd2404_import_read_snoops,opd2404_import_rw_pin_snoops);
    if (coherence || vm->poisoned()) {
        setStatus("gpu=coherency_error st=%x",unsigned(coherence));
        return;
    }
    if (stage==3 && native_adreno_owned_coherent && native_adreno_io_coherent) {
        native_adreno_wc_enabled=0;
        gA750DeviceInfo.flags |= NativeAdrenoDeviceCachedCoherent;
        padInitA750SlabPool();
    }
    const unsigned ias = NativeAdrenoGpuContextInputBits ? NativeAdrenoGpuContextInputBits() : 36;
    gA750DeviceInfo.va_size = (ias > 32) ? ((1ULL << ias) - GpuClientVaStart) : 0;
    const IOReturn pub = native_adreno_publish(vm, gSubmit, &gRing, &rclock,
                                               tSt ? nullptr : &gTimer, &gA750DeviceInfo, ias, 40);
    if (pub != kIOReturnSuccess) {
        setStatus("gpu=pub_fail st=%x", unsigned(pub));
        return;
    }
    logRow(9, "native_adreno_publish ABI v2 (0x43051401) OK!");

    // 12. Publish IOAcceleratorES + NativeAdrenoMetal when gpu-metal=1.
    if (bootArg("gpu-metal", 0) == 1) publishMetalService();

    caiGovernorHfi=hfi;
    padStartA750Dcvs();
    native_gpu_power_stage = 0x99;
    setStatus("gpu=READY a750v2 ias=%u metal=%u", ias, bootArg("gpu-metal", 0));

    // A tracing boot can still request one post-start board/display snapshot.
    if (bootArg("cai-t", 0) == 1) {
        IOSleep(15000);
        cai_board_status();
        cai_display_sample();
    }
    // All mappings and the copied HFI/ring callbacks are owned by the device.
    // End the bring-up thread. Fault paths and registry diagnostics remain live.
    thread_terminate(current_thread());
}

} // namespace

extern "C" void sheng_gpu_power_probe(void) {
    if (!bootArg("gpu-power", 0)) return;
    thread_t th = nullptr;
    if (kernel_thread_start(probeThread, nullptr, &th) == KERN_SUCCESS && th)
        thread_deallocate(th);
}

// CP timestamps use the same CX window as the existing GMU busy counter.
// No new MMIO mappings. Never use a masked/invalid sample as a timestamp.
static int padReadA750HfiCore(uint32_t reg, uint32_t &value) {
    if ((reg!=0x1f880u && reg!=0x1f881u) || !gGmuVa ||
        !__atomic_load_n(&caiCounterMode,__ATOMIC_ACQUIRE)) return -1;
    return mmioRd32(0x03d00000u + reg*4u,&value)?0:-1;
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// The Gen7 CP writes its 19.2 MHz ALWAYS_ON counter into both timeline stamps.
// gen7_9_0_read_alwayson uses its GMU CX alias for CPU reads over AHB.
static int padReadA750HfiCore(uint32_t reg, uint32_t &value);
static IOLock *padPhaseLock;
static void caiInitPhases() {
    if (__atomic_load_n(&padPhaseLock,__ATOMIC_ACQUIRE)) return;
    auto *lock=IOLockAlloc();
    IOLock *none=nullptr;
    if (lock && !__atomic_compare_exchange_n(&padPhaseLock,&none,lock,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED))
        IOLockFree(lock);
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Gen7.9.1 BR counter slot zero in each block. The selector and counter
// addresses are dword indices from OnePlus gen7_reg.h. We only read a slot
// when it already selects the zero countable in a7xx_perfcntrs.xml.
static constexpr struct PadBlockCounter {
    const char *key;
    uint32_t selector, low;
} padBlockCounters[] = {
    {"GxCycles",     0x0507, 0x031c}, // RBBM_ALWAYS_COUNT
    {"ShaderBusy",   0xae80, 0x03a6},
    {"TextureBusy",  0xb610, 0x038e},
    {"UcheBusy",     0x0e1c, 0x0376},
    {"RenderBusy",   0x8e10, 0x03d6},
    {"CcuBusy",      0x8e18, 0x035c},
};
static constexpr unsigned padBlockCount = sizeof(padBlockCounters) / sizeof(padBlockCounters[0]);
struct PadBlockSample {
    uint64_t startNs, endNs, sequence, resetEpoch, generation, cycles[padBlockCount];
    uint32_t valid;
};
static PadBlockSample padBlockSample;
static uint64_t padNextBlockSample;
static bool caiBlocksReady() {
    return __atomic_load_n(&caiCounterMode, __ATOMIC_ACQUIRE) == 2u;
}

static bool padReadBlockCounter(const PadBlockCounter &reg, uint64_t &value, bool &failed)
{
    const auto read = [&](uint32_t index, uint32_t *word) {
        if (!caiBlocksReady() || !caiGxReadable() || !caiBlocksReady() ||
            ringRead(nullptr, index, word) || *word == 0xdeadbeefu || *word == UINT32_MAX)
            failed = true;
        return failed;
    };
    uint32_t sel, high, low, last;
    if (read(reg.selector, &sel) || sel) return false;
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        if (read(reg.low + 1, &high) ||
            read(reg.low, &low) ||
            read(reg.low + 1, &last)) return false;
        if (high != last) continue;
        if (high == UINT32_MAX || read(reg.selector, &sel) || sel) return false;
        value = uint64_t(high) << 32 | low;
        return true;
    }
    return false;
}

// Stop checking the clock on every job after a diagnostic window closes.
// A concurrent IORegistry read can renew it without taking the submit lock.
static bool padSampleWindow(uint64_t &deadline, uint64_t &now)
{
    auto until = __atomic_load_n(&deadline, __ATOMIC_ACQUIRE);
    if (!until) return false;
    now = mach_absolute_time();
    if (now < until) return true;
    __atomic_compare_exchange_n(&deadline, &until, uint64_t(0), false,
                                __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    return false;
}

// Called under the submit lock at retirement while GX is powered. A registry
// query requests a short collection window and returns the latest snapshot.
static void padSampleBlockCycles()
{
    uint64_t now;
    if (!padSampleWindow(padBlockDeadline, now) || now < padNextBlockSample ||
        !__atomic_load_n(&padPhaseLock, __ATOMIC_ACQUIRE) || !caiBlocksReady()) return;
    clock_interval_to_deadline(50, kMillisecondScale, &padNextBlockSample);
    PadBlockSample next{};
    absolutetime_to_nanoseconds(now, &next.startNs);
    next.resetEpoch = __atomic_load_n(&padBlockEpoch, __ATOMIC_ACQUIRE);
    bool failed = false;
    for (unsigned i = 0; i < padBlockCount && !failed; ++i) {
        if (padReadBlockCounter(padBlockCounters[i], next.cycles[i], failed)) next.valid |= 1u << i;
        if (i == 0 && !(next.valid & 1u)) break; // no reference cycle counter
    }
    absolutetime_to_nanoseconds(mach_absolute_time(), &next.endNs);
    if (failed || !caiBlocksReady() ||
        next.resetEpoch != __atomic_load_n(&padBlockEpoch, __ATOMIC_ACQUIRE)) next.valid = 0;
    IOLockLock(padPhaseLock);
    next.sequence = padBlockSample.sequence + 1;
    bool changed = next.valid != padBlockSample.valid || next.resetEpoch != padBlockSample.resetEpoch;
    for (unsigned i = 0; i < padBlockCount; ++i) {
        if ((next.valid & (1u << i)) && next.cycles[i] < padBlockSample.cycles[i]) changed = true;
    }
    next.generation = padBlockSample.generation + unsigned(changed);
    padBlockSample = next;
    IOLockUnlock(padPhaseLock);
}

extern "C" bool caiSerializeBlockCycles(void *, void *, OSSerialize *serializer)
{
    if (!__atomic_load_n(&padPhaseLock, __ATOMIC_ACQUIRE)) return false;
    IOLockLock(padPhaseLock);
    const auto epoch = __atomic_load_n(&padBlockEpoch, __ATOMIC_ACQUIRE);
    if (padBlockSample.resetEpoch != epoch || !caiBlocksReady() ||
        mach_absolute_time() >= __atomic_load_n(&padBlockDeadline, __ATOMIC_ACQUIRE)) padBlockSample.valid = 0;
    auto sample = padBlockSample;
    sample.resetEpoch = epoch;
    if (caiBlocksReady()) {
        uint64_t deadline;
        clock_interval_to_deadline(4, kSecondScale, &deadline);
        __atomic_store_n(&padBlockDeadline, deadline, __ATOMIC_RELEASE);
    }
    IOLockUnlock(padPhaseLock);
    OSSharedPtr<OSDictionary> data(OSDictionary::withCapacity(padBlockCount + 6), OSNoRetain);
    if (!data) return false;
    const auto put = [&](const char *key, uint64_t value) {
        OSSharedPtr<OSNumber> number(OSNumber::withNumber(value, 64), OSNoRetain);
        return number && data->setObject(key, number.get());
    };
    if (!put("StartNS", sample.startNs) || !put("EndNS", sample.endNs) ||
        !put("Sequence", sample.sequence) || !put("ResetEpoch", sample.resetEpoch) ||
        !put("Generation", sample.generation) || !put("ValidMask", sample.valid)) return false;
    for (unsigned i = 0; i < padBlockCount; ++i) {
        if (!put(padBlockCounters[i].key, sample.cycles[i])) return false;
    }
    return data->serialize(serializer);
}

#include <libkern/c++/OSData.h>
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

static uint64_t padPhaseDeadline;
static struct PadJobStart {
    uint32_t fence;
    uint32_t vote;
    uint64_t tick;
    uint32_t atLatch;
    bool behind;
} padJobStarts[64]; // Same slot assignment as the ring's CP timestamp page.
// A sampled entry lives from successful submit to the retirement callback.
// This measures outstanding host work, including completed but unreaped jobs.
// Do not confuse it with ring occupancy or assume every job draws a frame.
static uint64_t padSampledPending;

static struct PadJobTotals {
    uint64_t observed, rejected, overwritten, before, commands, after;
    uint64_t beforeOverFrame, commandsOverFrame, afterOverFrame, nearStart, nearEnd;
    uint64_t wsJobs, wsCommands, wsOver, wsBefore, wsAfter;
    uint64_t wsBehind, wsBehindTicks, wsBehindOver, wsQueueLong, wsAcrossLatch;
    uint64_t contactJobs, contactTicks, over144, over120, over72;
    struct { uint64_t jobs, cp, over; } sameVote[3];
} padJobTotals;

static uint64_t padReadJobClock()
{
    constexpr uint32_t lowReg = 0x1f880, highReg = 0x1f881;
    uint32_t high, low, again;
    if (padReadA750HfiCore(highReg, high) || padReadA750HfiCore(lowReg, low) ||
        padReadA750HfiCore(highReg, again) || high == UINT32_MAX || again == UINT32_MAX)
        return 0;
    if (again != high && (again != high + 1 || padReadA750HfiCore(lowReg, low)))
        return 0;
    return (uint64_t(again) << 32) | low;
}

extern "C" uint64_t opd2404_job_start_tick()
{
    // IORegistry readers request short windows. Idle and unobserved jobs do
    // not access the GPU register for this property.
    uint64_t now;
    if (!padSampleWindow(padPhaseDeadline, now)) return 0;
    const uint64_t tick = padReadJobClock();
    return tick ? tick : UINT64_MAX;
}

extern "C" void opd2404_job_issued(uint32_t fence, uint64_t tick)
{
    // The submit lock serializes both slot callbacks. Zero ticks are empty.
    // Always invalidate a displaced sample even if sampling has stopped.
    auto &slot = padJobStarts[fence & 63];
    if (!tick && !slot.tick) return;
    if (slot.tick) {
        IOLockLock(padPhaseLock);
        ++padJobTotals.overwritten;
        IOLockUnlock(padPhaseLock);
    }
    const uint64_t bit=1ull<<(fence&63u);
    padSampledPending &= ~bit;
    slot = {fence, tick ? __atomic_load_n(&native_gpu_dcvs[1], __ATOMIC_RELAXED) : 0u, tick,
            tick ? __atomic_load_n(&opd2404_direct_latches,__ATOMIC_RELAXED) : 0u,
            padSampledPending!=0};
    if (tick && tick!=UINT64_MAX) padSampledPending |= bit;
}

extern "C" void opd2404_job_retired(uint32_t fence, uint32_t stampStatus,
                                    uint64_t start, uint64_t end, uint32_t replays, bool compositor)
{
    caiGpuJobCost(stampStatus,start,end,replays,compositor);
    auto &slot = padJobStarts[fence & 63];
    if (!slot.tick || slot.fence != fence) {
        padSampleBlockCycles();
        
        return;
    }
    const uint64_t issued = slot.tick;
    slot.tick = 0;
    padSampledPending &= ~(1ull<<(fence&63u));

    const uint64_t r5Lo = compositor ? mach_absolute_time() : 0;
    const uint64_t retired = padReadJobClock();
    const uint64_t r5Hi = compositor ? mach_absolute_time() : 0;
    IOLockLock(padPhaseLock);
    if (stampStatus == 31 && !replays && issued <= start && start < end && end <= retired &&
        retired - issued < 60 * UINT64_C(19200000)) {
        const int hz=__atomic_load_n(&opd2404_panel_active_hz,__ATOMIC_RELAXED);
        const uint64_t frame = 19200000u / (hz>=30 && hz<=144 ? unsigned(hz) : 60u);
        if (compositor) {
            ++padJobTotals.wsJobs;
            // Durations in 19.2 MHz CP ticks. Last two words bound the
            // retirement counter read on the CPU uptime clock (ns).
            r5FrameTrace.record(padJobTotals.wsJobs, fence, start-issued, end-start,
                                retired-end, R5FrameTrace::ns(r5Lo), R5FrameTrace::ns(r5Hi));
            if (slot.behind) {
                ++padJobTotals.wsBehind;
                padJobTotals.wsBehindTicks+=start-issued;
                padJobTotals.wsBehindOver+=end-start>frame;
            }
            padJobTotals.wsQueueLong+=start-issued>frame;
            padJobTotals.wsAcrossLatch+=slot.atLatch!=__atomic_load_n(&opd2404_direct_latches,__ATOMIC_RELAXED);
            // These are requested levels at the two endpoints, not clocks.
            // Exclude transitions and invalid votes. Only sampled jobs reach
            // this branch. The normal path does no additional register reads.
            const uint32_t v = slot.vote;
            if (v && v <= padTopLevel && v == __atomic_load_n(&native_gpu_dcvs[1], __ATOMIC_RELAXED)) {
                auto &band = padJobTotals.sameVote[v < 6u ? 0 : v == 6u ? 1 : 2];
                ++band.jobs;
                band.cp += end - start;
                band.over += end - start > frame;
            }
            if (caiGpuInteraction()) {
                const uint64_t ticks = end - start;
                ++padJobTotals.contactJobs;
                padJobTotals.contactTicks += ticks;
                padJobTotals.over144 += ticks > 19200000u / 144u;
                padJobTotals.over120 += ticks > 19200000u / 120u;
                padJobTotals.over72 += ticks > 19200000u / 72u;
            }
            padJobTotals.wsBefore+=start-issued;
            padJobTotals.wsCommands+=end-start;
            padJobTotals.wsAfter+=retired-end;
            padJobTotals.wsOver+=end-start>frame;
        }
        ++padJobTotals.observed;
        padJobTotals.before += start - issued;
        padJobTotals.commands += end - start;
        padJobTotals.after += retired - end;
        padJobTotals.beforeOverFrame += start - issued > frame;
        padJobTotals.commandsOverFrame += end - start > frame;
        padJobTotals.afterOverFrame += retired - end > frame;
        padJobTotals.nearStart += start - issued < 1920;
        padJobTotals.nearEnd += retired - end < 1920;
    } else {
        ++padJobTotals.rejected;
    }
    IOLockUnlock(padPhaseLock);
    padSampleBlockCycles();
    
}


extern "C" bool caiSerializeJobPhases(void *, void *, OSSerialize *serializer)
{
    uint64_t deadline, uptime;
    if (!__atomic_load_n(&padPhaseLock,__ATOMIC_ACQUIRE)) return false;
    IOLockLock(padPhaseLock);
    clock_interval_to_deadline(4, kSecondScale, &deadline);
    __atomic_store_n(&padPhaseDeadline, deadline, __ATOMIC_RELEASE);
    absolutetime_to_nanoseconds(mach_absolute_time(), &uptime);
    const auto counts = padJobTotals;
    IOLockUnlock(padPhaseLock);
    // Same lifetime counters as the older cai-fence report. Sample only at
    // registry read time. These are not deltas from the 4 s job sampler.
    // The Adreno writers can advance between individual 64-bit reads.
    auto readWait = [](volatile uint64_t *p) { return __atomic_load_n(p, __ATOMIC_RELAXED); };
    const struct { const char *name; uint64_t value; } fields[] = {
        {"UserFenceWaits",readWait(&native_adreno_wait_outer[0])},
        {"UserFenceTotalUS",readWait(&native_adreno_wait_outer[1])},
        {"UserFenceMaxUS",readWait(&native_adreno_wait_outer[3])},
        {"UserFenceIRQ",readWait(&native_adreno_fence_wake[3])},
        {"UserFencePeriodic",readWait(&native_adreno_fence_wake[6])},
        {"UserFenceTimeouts",readWait(&native_adreno_fence_wake[5])},
        {"SameVoteBelow6Jobs",counts.sameVote[0].jobs},{"SameVoteBelow6CP",counts.sameVote[0].cp},
        {"SameVoteBelow6Over",counts.sameVote[0].over},
        {"SameVote6Jobs",counts.sameVote[1].jobs},{"SameVote6CP",counts.sameVote[1].cp},
        {"SameVote6Over",counts.sameVote[1].over},
        {"SameVoteAbove6Jobs",counts.sameVote[2].jobs},{"SameVoteAbove6CP",counts.sameVote[2].cp},
        {"SameVoteAbove6Over",counts.sameVote[2].over},
        {"ContactJobs",counts.contactJobs},{"ContactTicks",counts.contactTicks},
        {"ContactOver144",counts.over144},{"ContactOver120",counts.over120},
        {"ContactOver72",counts.over72},{"CompositorJobs",counts.wsJobs},{"CompositorCP",counts.wsCommands},
        {"CompositorOver",counts.wsOver},{"CompositorBefore",counts.wsBefore},
        {"CompositorBehind",counts.wsBehind},{"CompositorBehindTicks",counts.wsBehindTicks},
        {"CompositorBehindOver",counts.wsBehindOver},{"CompositorQueueLong",counts.wsQueueLong},
        {"CompositorAcrossLatch",counts.wsAcrossLatch},
        {"CompositorAfter",counts.wsAfter},{"UptimeNS", uptime}, {"ObservedJobs", counts.observed}, {"RejectedJobs", counts.rejected},
        {"OverwrittenJobs", counts.overwritten}, {"SubmitToStartTicks", counts.before},
        {"CPSpanTicks", counts.commands}, {"EndToRetireTicks", counts.after},
        {"SubmitToStartOverFrame", counts.beforeOverFrame}, {"CPSpanOverFrame", counts.commandsOverFrame},
        {"EndToRetireOverFrame", counts.afterOverFrame},
        {"SubmitWithin100US", counts.nearStart}, {"RetireWithin100US", counts.nearEnd}
    };
    OSSharedPtr<OSDictionary> sample(OSDictionary::withCapacity(sizeof(fields) / sizeof(fields[0])), OSNoRetain);
    if (!sample) return false;
    for (const auto &field : fields) {
        OSSharedPtr<OSNumber> value(OSNumber::withNumber(field.value, 64), OSNoRetain);
        if (!value || !sample->setObject(field.name, value.get())) return false;
    }
    return sample->serialize(serializer);
}

static R5FrameTrace r5HidTrace;
extern "C" uint64_t r5TouchBegin() {
    uint64_t now;
    return padSampleWindow(padPhaseDeadline,now) ? now : 0;
}
extern "C" void r5TouchEnd(uint64_t begin, uint64_t end, unsigned seq, unsigned last,
                           uint64_t before, uint64_t after) {
    // Only the panel publishes here. Never block it, even if two diagnostic
    // publishers overlap. The native sequence discloses skipped callbacks.
    static uint64_t serial;
    static unsigned busy;
    if (__atomic_exchange_n(&busy,1u,__ATOMIC_ACQUIRE)) return;
    r5HidTrace.record(++serial,R5FrameTrace::ns(begin),R5FrameTrace::ns(end),
                      seq,last,before,after);
    __atomic_store_n(&busy,0u,__ATOMIC_RELEASE);
}
extern "C" void r5SnapshotJobs(OSDictionary *dst) {
    r5HidTrace.snapshot(dst, "TouchTraceV1");
    r5FrameTrace.snapshot(dst, "CPTraceV1");
}
