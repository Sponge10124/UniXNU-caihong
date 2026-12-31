// SPDX-License-Identifier: BSD-2-Clause-Patent
// OPD2404 native macOS brightness slider service (AppleARMBacklight conformance).
// Wraps PadBacklight.cpp's dual-KTZ8866 11-bit I2C driver behind the IOKit interface
// expected by macOS WindowServer / CoreBrightness / DisplayServices.
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOPlatformExpert.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSSymbol.h>
#include <pexpert/pexpert.h>
#include <mach/kmod.h>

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

extern "C" IOReturn opd2404_panel_apply_hz(unsigned, unsigned *);
extern kmod_info_t g_kernel_kmod_info;
extern "C" int opd2404_backlight_get_level(int32_t *outLevel);
extern "C" int opd2404_backlight_set_level(uint32_t level);
extern "C" int opd2404_backlight_get_hw_level(int32_t *outHwReg);
extern "C" int opd2404_backlight_set_hw_level(uint32_t hwReg);
extern "C" volatile uint32_t opd2404_backlight_power_epoch __attribute__((weak_import));

// [0] stage (1=init, 3=published, 4=published as AppleARMBacklight, <0=error)
// [1] brightness setProperties requests
// [2] last requested level (0..2047)
// [3] last fade ms
// [4] last raw brightness-nits (16.16)
// [5] last hardware set_level rc
// [6] hardware writes executed
// [7] initial readback level
extern "C" {
volatile int32_t opd2404_backlight_service_stats[8];
}

namespace {
constexpr uint32_t kMinNits = 2u;
constexpr uint32_t kMidNits = 67u;
constexpr uint32_t kMaxNits = 600u;
constexpr uint32_t kAndroidMaxManualLevel = 1919u; // KTZ8866 direct 11-bit hwReg at 600.2 nits (bl_lvl=1798)
constexpr uint32_t kMaxLevel = kAndroidMaxManualLevel;
constexpr uint32_t kStepMs = 8u;                   // v520: 120 Hz smooth brightness stepping

// Calibrated 1:1 mapping between macOS corebrightnessd brightness-nits (16.16 fixed-point,
// observed with Lmin=2 / Lmid=140 / Lmax=500 across DisplayServices slider 0.00..1.00) and
// OPD2404 stock Android logical bl_lvl (min=2 -> 2.33 nits, normal max=1798 -> 600.22 nits,
// HBM max=2047 -> 846.09 nits) fed into PadBacklight.cpp's KTZ8866 backlight_map[2048].
struct BrightnessKnot {
    uint32_t macNits16;
    uint32_t blLevel;
    uint32_t realMilliNits; // CSOT-NT36532 factory LUT (display_brightness_config_csot-novatek.xml)
};

// v514 true 1:1 physical CSOT-NT36532 nits LUT: CoreBrightness ramps geometrically
// in physical nits (2.00 -> 2.94 -> 4.31 -> ... -> 140 -> 500 nits). Aligning macNits16
// to realMilliNits eliminates the 9.4x wake step-1->2 flash and 6x lock-screen drop cliff.
// v520: Direct KTZ8866 11-bit exponential hwReg knots (135..1919 = 1,785 smooth ~0.32%/LSB steps),
// eliminating the 6.5x low-brightness quantization loss of integer Android bl_lvl (2..1798).
static constexpr BrightnessKnot kBrightnessCurve[] = {
    { 0x0000000u,    0u,      0u }, //   0.00 nits -> backlight OFF
    { 0x0020000u,  135u,   2330u }, //   2.00 nits -> ktz=135
    { 0x0060000u,  332u,   6000u }, //   6.00 nits -> ktz=332
    { 0x00c0000u,  653u,  12000u }, //  12.00 nits -> ktz=653
    { 0x017c28fu,  850u,  23760u }, //  23.76 nits -> ktz=850
    { 0x02035c3u,  949u,  32210u }, //  32.21 nits -> ktz=949
    { 0x029f333u, 1036u,  41950u }, //  41.95 nits -> ktz=1036
    { 0x0366e14u, 1113u,  54430u }, //  54.43 nits -> ktz=1113
    { 0x043599au, 1183u,  67350u }, //  67.35 nits -> ktz=1183
    { 0x063b852u, 1310u,  99720u }, //  99.72 nits -> ktz=1310
    { 0x08e8f5cu, 1425u, 142560u }, // 142.56 nits -> ktz=1425
    { 0x0c335c3u, 1533u, 195210u }, // 195.21 nits -> ktz=1533
    { 0x10ae3d7u, 1634u, 266890u }, // 266.89 nits -> ktz=1634
    { 0x160a666u, 1732u, 352650u }, // 352.65 nits -> ktz=1732
    { 0x1d470a4u, 1826u, 468440u }, // 468.44 nits -> ktz=1826
    { 0x2580000u, 1919u, 600224u }, // 600.00 nits -> ktz=1919 (600.22 real nits)
};
constexpr unsigned kCurveCount = sizeof(kBrightnessCurve) / sizeof(kBrightnessCurve[0]);

volatile uint64_t gRequest = 0;

uint64_t nowAbs() { return mach_absolute_time(); }

uint32_t levelForNits(int32_t fixed) {
    if (fixed <= 0) return 0u;
    const uint32_t raw = static_cast<uint32_t>(fixed);
    if (raw <= kBrightnessCurve[1].macNits16) {
        // Gentle sub-minimum dim while keeping backlight on (>0 -> at least 1).
        const uint64_t v = (static_cast<uint64_t>(raw) * kBrightnessCurve[1].blLevel +
                            kBrightnessCurve[1].macNits16 / 2u) / kBrightnessCurve[1].macNits16;
        return v < 1u ? 1u : static_cast<uint32_t>(v);
    }
    if (raw >= kBrightnessCurve[kCurveCount - 1u].macNits16) {
        // v517: Clamp 500 nits ceiling to kAndroidMaxManualLevel (1798 = 600.2 nits) instead
        // of jumping 1.41x straight to kMaxLevel (2047 = 846 nits HBM).
        return kAndroidMaxManualLevel;
    }
    for (unsigned i = 1u; i + 1u < kCurveCount; ++i) {
        const auto &a = kBrightnessCurve[i];
        const auto &b = kBrightnessCurve[i + 1u];
        if (raw <= b.macNits16) {
            const uint64_t span = b.macNits16 - a.macNits16;
            const uint64_t pos = raw - a.macNits16;
            const uint64_t delta = b.blLevel - a.blLevel;
            return static_cast<uint32_t>(a.blLevel + (pos * delta + span / 2u) / span);
        }
    }
    return kAndroidMaxManualLevel;
}

static inline uint32_t r2Fade(uint32_t cur,uint32_t goal) {
    // 8 ms per tick, half the remaining distance with symmetric rounding.
    return cur<goal ? cur+(goal-cur+1)/2 : cur-(cur-goal+1)/2;
}

uint32_t nitsForLevel(uint32_t lvl) {
    if (lvl == 0u) return 0u;
    if (lvl >= kMaxLevel) return kBrightnessCurve[kCurveCount - 1u].macNits16;
    for (unsigned i = 0u; i + 1u < kCurveCount; ++i) {
        const auto &a = kBrightnessCurve[i];
        const auto &b = kBrightnessCurve[i + 1u];
        if (lvl <= b.blLevel) {
            const uint64_t span = b.blLevel - a.blLevel;
            const uint64_t pos = lvl - a.blLevel;
            const uint64_t delta = b.macNits16 - a.macNits16;
            return static_cast<uint32_t>(a.macNits16 + (pos * delta + span / 2u) / span);
        }
    }
    return kBrightnessCurve[kCurveCount - 1u].macNits16;
}

[[maybe_unused]] uint32_t realMilliNitsForLevel(uint32_t lvl) {
    if (lvl == 0u) return 0u;
    if (lvl >= kMaxLevel) return kBrightnessCurve[kCurveCount - 1u].realMilliNits;
    for (unsigned i = 0u; i + 1u < kCurveCount; ++i) {
        const auto &a = kBrightnessCurve[i];
        const auto &b = kBrightnessCurve[i + 1u];
        if (lvl <= b.blLevel) {
            const uint64_t span = b.blLevel - a.blLevel;
            const uint64_t pos = lvl - a.blLevel;
            const uint64_t delta = b.realMilliNits - a.realMilliNits;
            return static_cast<uint32_t>(a.realMilliNits + (pos * delta + span / 2u) / span);
        }
    }
    return kBrightnessCurve[kCurveCount - 1u].realMilliNits;
}
} // namespace

// Legacy callers provide signed 16.16 nits or a raw panel level.
// DisplayBrightness contains whole nits, with physical nits taking precedence.
static bool caiBrightness(OSDictionary *dict, uint32_t &goal, uint32_t &ms, int32_t &raw, unsigned &kind) {
    ms = 0;
    if (auto *n = OSDynamicCast(OSNumber,dict->getObject("brightness-nits"))) {
        raw = static_cast<int32_t>(n->unsigned32BitValue());
        if (auto *fade = OSDynamicCast(OSNumber,dict->getObject("FadePeriod"))) {
            uint64_t duration = (static_cast<uint64_t>(fade->unsigned32BitValue()) * 1000) >> 16;
            ms = duration > 5000 ? 5000 : static_cast<uint32_t>(duration);
        }
        kind = 1;
    } else if (auto *n = OSDynamicCast(OSNumber,dict->getObject("IOMFBBrightnessLevel"))) {
        if (n->unsigned64BitValue()>0x7fffffffu) return false;
        raw=static_cast<int32_t>(n->unsigned32BitValue());
        kind=5;
    } else if (auto *n = OSDynamicCast(OSNumber,dict->getObject("brightness"))) {
        int32_t level = static_cast<int32_t>(n->unsigned32BitValue());
        goal = level < 0 ? 0 : static_cast<uint32_t>(level) > kMaxLevel ? kMaxLevel : static_cast<uint32_t>(level);
        if (auto *fade = OSDynamicCast(OSNumber,dict->getObject("FadePeriod"))) {
            uint64_t duration = (static_cast<uint64_t>(fade->unsigned32BitValue()) * 1000) >> 16;
            ms = duration > 5000 ? 5000 : static_cast<uint32_t>(duration);
        }
        kind = 2;
        return true;
    } else {
        auto *db = OSDynamicCast(OSDictionary,dict->getObject("DisplayBrightness"));
        if (!db) return false;
        auto *physical = OSDynamicCast(OSNumber,db->getObject("NitsPhysical"));
        auto *value = physical ? physical : OSDynamicCast(OSNumber,db->getObject("Nits"));
        if (!value) return false;
        const uint64_t nits = value->unsigned64BitValue();
        if (nits > 0x7fffffffu) return false;
        raw = static_cast<int32_t>((nits > kMaxNits ? kMaxNits : nits) << 16);
        kind = physical ? 3 : 4;
    }
    goal = levelForNits(raw);
    return true;
}

// Keep ownership and the pending level in one word, including while the timer consumes it.
// v515: Once CoreBrightness drives brightness-nits (kind=1) or brightness (kind=2), ignore
// DisplayBrightness (kind=3/4) logical target syncs so wake/lock ramps never strobe to full nits!
static constexpr uint64_t caiServiceOwns = 1ULL << 62;
static constexpr uint64_t caiNitsOwns = 1ULL << 61;
static bool caiQueueBrightness(volatile uint64_t *slot,unsigned kind,uint32_t goal,uint32_t ms) {
    uint64_t old=__atomic_load_n(slot,__ATOMIC_ACQUIRE);
    do {
        if(kind==5 && (old & caiServiceOwns)) return false;
        if((kind==3 || kind==4) && (old & caiNitsOwns)) return false;
        uint64_t pending=(1ULL<<63) | (uint64_t(goal)<<16) | ms;
        if(kind!=5) pending|=caiServiceOwns;
        if(kind==1 || kind==2 || (old & caiNitsOwns)) pending|=caiNitsOwns;
        if(__atomic_compare_exchange_n(slot,&old,pending,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return true;
    } while(true);
}

extern "C" { unsigned cai_bl_calls, cai_bl_kind; }
class PadBacklightService : public IOService {
    OSDeclareDefaultStructors(PadBacklightService)
    IOWorkLoop *loop = nullptr;
    IOTimerEventSource *requestTimer = nullptr;
    IOTimerEventSource *fadeTimer = nullptr;
    uint32_t level = kMaxLevel / 2u;
    uint32_t from = kMaxLevel / 2u;
    uint32_t to = kMaxLevel / 2u;
    uint64_t startTime = 0;
    uint64_t period = 0;
    uint64_t lastPublishAbs = 0;
    uint64_t publishMinGapAbs = 0;
    uint32_t lastPowerEpoch = 0;
    unsigned refreshBusy = 0;
    bool smoothing = false;
    bool writeError = false;

    static inline const OSMetaClass *gAppleClass = nullptr;
    static inline bool gImpersonating = false;

    bool impersonate() {
        const OSSymbol *name = OSSymbol::withCString("AppleARMBacklight");
        gAppleClass = name ? OSMetaClass::getMetaClassWithName(name) : nullptr;
        OSSafeReleaseNULL(name);
        if (!gAppleClass) return false;
#if __has_feature(ptrauth_calls)
        __atomic_store_n(&gImpersonating, true, __ATOMIC_RELEASE);
        return true;
#else
        return false;
#endif
    }

    void publishLevel(uint32_t value) {
        if (value>kMaxLevel) value=kMaxLevel;
        OSDictionary *brightness = OSDictionary::withCapacity(3);
        OSDictionary *milliNits = OSDictionary::withCapacity(3);
        OSDictionary *parameters = OSDictionary::withCapacity(2);
        OSNumber *min = OSNumber::withNumber(0ULL, 32);
        OSNumber *max = OSNumber::withNumber(static_cast<uint64_t>(kMaxLevel), 32);
        OSNumber *cur = OSNumber::withNumber(static_cast<uint64_t>(value), 32);
        const uint32_t curNits16 = nitsForLevel(value);
        OSNumber *minMilli = OSNumber::withNumber(static_cast<uint64_t>(kMinNits) * 1000ULL, 32);
        OSNumber *maxMilli = OSNumber::withNumber(static_cast<uint64_t>(kMaxNits) * 1000ULL, 32);
        OSNumber *curMilli = OSNumber::withNumber((static_cast<uint64_t>(curNits16) * 1000ULL) >> 16, 32);
        if (OSNumber *nitsNum = OSNumber::withNumber(static_cast<uint64_t>(curNits16), 32)) {
            setProperty("brightness-nits", nitsNum);
            nitsNum->release();
        }
        if (brightness && milliNits && parameters && min && max && cur && minMilli && maxMilli && curMilli) {
            brightness->setObject("min", min);
            brightness->setObject("max", max);
            brightness->setObject("value", cur);
            milliNits->setObject("min", minMilli);
            milliNits->setObject("max", maxMilli);
            milliNits->setObject("value", curMilli);
            parameters->setObject("brightness", brightness);
            parameters->setObject("BrightnessMilliNits", milliNits);
            setProperty("IODisplayParameters", parameters);
        }
        OSSafeReleaseNULL(min);
        OSSafeReleaseNULL(max);
        OSSafeReleaseNULL(cur);
        OSSafeReleaseNULL(minMilli);
        OSSafeReleaseNULL(maxMilli);
        OSSafeReleaseNULL(curMilli);
        OSSafeReleaseNULL(brightness);
        OSSafeReleaseNULL(milliNits);
        OSSafeReleaseNULL(parameters);
    }

    void publishCalibration() {
        // v520: C-infinity smooth 33-point 16.16 perceptual curve ln L(t) = a*t^2 + b*t + c
        // passing exactly through (0, 2.00), (0.5, 67.00), (1.0, 600.00) nits (zero 53% kink!).
        static const int32_t table[33] = {
            0x0020000, 0x00296c8, 0x0035590, 0x004459b, 0x00571f3, 0x006e7a6, 0x008b602, 0x00aeed9,
            0x00da6bb, 0x010f534, 0x014f4fb, 0x019c41c, 0x01f8412, 0x02659c8, 0x02e6d89, 0x037ead3,
            0x0430004, 0x04fdde5, 0x05eb70c, 0x06fbf14, 0x08329a0, 0x099293b, 0x0b1ee02, 0x0cda431,
            0x0ec7282, 0x10e7877, 0x133cc9a, 0x15c7aae, 0x18881f3, 0x1b7d383, 0x1ea50df, 0x21fcab7,
            0x2580000,
        };
        if (OSData *marketing = OSData::withBytes(table, sizeof(table))) {
            setProperty("backlight-marketing-table", marketing);
            marketing->release();
        }
        if (OSData *lmax = OSData::withBytes(&table[32], sizeof(table[32]))) {
            setProperty("LmaxProduct", lmax);
            lmax->release();
        }
        static const struct { const char *key; uint32_t nits; } kProducts[] = {
            { "LminProduct", kMinNits },
            { "LmidProduct", kMidNits },
        };
        for (const auto &p : kProducts) {
            if (OSNumber *v = OSNumber::withNumber(static_cast<uint64_t>(p.nits) << 16, 32)) {
                setProperty(p.key, v);
                v->release();
            }
        }
        OSDictionary *cal = OSDictionary::withCapacity(6);
        if (!cal) return;
        static const struct { const char *key; uint32_t nits; } kFields[] = {
            { "lMinProduct", kMinNits }, { "lMidProduct", kMidNits }, { "lMaxProduct", kMaxNits },
            { "lMinPanel",   kMinNits }, { "lMidPanel",   kMidNits }, { "lMaxPanel",   kMaxNits },
        };
        for (const auto &f : kFields) {
            if (OSNumber *n = OSNumber::withNumber(static_cast<uint64_t>(f.nits) << 16, 32)) {
                cal->setObject(f.key, n);
                n->release();
            }
        }
        setProperty("backlight-calibration-parameters", cal);
        cal->release();
    }

    void applyHardwareLevel(uint32_t next, bool forcePublish) {
        const int rc = opd2404_backlight_set_hw_level(next);
        opd2404_backlight_service_stats[5] = rc;
        opd2404_backlight_service_stats[6] = opd2404_backlight_service_stats[6] + 1;
        if (rc) {
            smoothing=false;
            if (!writeError) UNIXNU_FIX_FALLBACK("Stage-2","Brightness","KTZ8866",
                "retain=%u requested=%u rc=%d",level,next,rc);
            writeError=true;
        } else {
            writeError=false;
            level = next;
            const uint64_t now = nowAbs();
            if (forcePublish || !publishMinGapAbs || now - lastPublishAbs >= publishMinGapAbs) {
                lastPublishAbs = now;
                publishLevel(next);
            }
        }
    }

    static void fadeStep(OSObject *owner, IOTimerEventSource *sender) {
        // Static cast because getMetaClass() answers AppleARMBacklight once impersonating.
        PadBacklightService *self = static_cast<PadBacklightService *>(owner);
        if (!self) return;
        const uint64_t elapsed = nowAbs() - self->startTime;
        uint32_t next=self->to;
        if (self->smoothing && self->period && elapsed<self->period) {
            next=r2Fade(self->level,self->to);
        } else if (self->period && elapsed<self->period) {
            const int64_t delta=int64_t(self->to)-int64_t(self->from);
            next=uint32_t(int64_t(self->from)+delta*int64_t(elapsed)/int64_t(self->period));
        }
        const uint32_t curEpoch = &opd2404_backlight_power_epoch
            ? __atomic_load_n(&opd2404_backlight_power_epoch, __ATOMIC_ACQUIRE) : 0u;
        const bool powerChanged = (curEpoch != self->lastPowerEpoch);
        if (next != self->level || powerChanged || (self->period == 0 && next == 0)) {
            self->lastPowerEpoch = curEpoch;
            self->applyHardwareLevel(next, next == self->to);
        }
        if (next != self->to && (next == self->level)) sender->setTimeoutMS(kStepMs);
    }

    void beginFade(uint32_t goal, uint32_t ms) {
        if (smoothing && !ms && level && goal && to!=level && !writeError) {
            if (goal==to) return;
            const uint64_t now=nowAbs();
            if (now-startTime<period) {
                // Keep the armed timer. Its next tick advances the last
                // target even if a faster sequence of requests follows.
                to=goal;
                startTime=now;
                return;
            }
        }
        smoothing=false;
        fadeTimer->cancelTimeout();
        // v516: Guard against single-step un-faded 0<->high jumps (e.g. lock/wake without
        // CoreBrightness 60 Hz ramp) while leaving CoreBrightness's own small ramp steps untouched.
        if (ms == 0u && ((level == 0u && goal > 350u) || (goal == 0u && level > 350u))) {
            ms = 180u;
        } else if (ms == 0u && level > 0u && goal > 0u) {
            // v520: Auto-smooth discrete nonzero ms=0 slider jumps (>4 hwReg) with a bounded perceptual decay.
            const uint32_t diff = (goal > level) ? (goal - level) : (level - goal);
            if (diff > 4u) { ms=64u; smoothing=true; }
        }
        from = level;
        to = goal;
        startTime = nowAbs();
        nanoseconds_to_absolutetime(static_cast<uint64_t>(ms) * NSEC_PER_MSEC, &period);
        if(smoothing) fadeTimer->setTimeoutMS(kStepMs);
        else fadeStep(this, fadeTimer);
    }

    static void requestFired(OSObject *owner, IOTimerEventSource *) {
        PadBacklightService *self = static_cast<PadBacklightService *>(owner);
        if (!self) return;
        const uint64_t req = __atomic_fetch_and(&gRequest,caiServiceOwns|caiNitsOwns,__ATOMIC_ACQUIRE);
        if (req >> 63) {
            const uint32_t goal = static_cast<uint32_t>((req >> 16) & 0xffffu);
            const uint32_t ms = static_cast<uint32_t>(req & 0xffffu);
            self->beginFade(goal, ms);
        }
    }

public:
    bool startBacklightService() {
        loop = IOWorkLoop::workLoop();
        requestTimer = IOTimerEventSource::timerEventSource(this, &PadBacklightService::requestFired);
        fadeTimer = IOTimerEventSource::timerEventSource(this, &PadBacklightService::fadeStep);
        if (!loop || !requestTimer || !fadeTimer) return false;
        if (loop->addEventSource(requestTimer) || loop->addEventSource(fadeTimer)) return false;

        nanoseconds_to_absolutetime(50ULL * NSEC_PER_MSEC, &publishMinGapAbs);
        int32_t cur = -1;
        if (opd2404_backlight_get_hw_level(&cur) == 0 && cur >= 0 && cur <= 2047) {
            level = from = to = static_cast<uint32_t>(cur);
        }
        opd2404_backlight_service_stats[7] = cur;

        uint32_t control = 1u;
        PE_parse_boot_argn("backlight-control", &control, sizeof(control));
        bool impersonated = false;
        if (control == 1u && impersonate()) {
            setProperty("NativeSandboxGrantProcess", "WindowServer,corebrightnessd,backboardd");
            setProperty("backlight-control", true);
            static const uint8_t kForce = 1u;
            if (OSData *force = OSData::withBytes(&kForce, sizeof(kForce))) {
                setProperty("force-brightness-control", force);
                force->release();
            }
            impersonated = true;
        }
        uint64_t nm9StartNs=0;
        absolutetime_to_nanoseconds(nowAbs(),&nm9StartNs);
        setProperty("UniXNUProfileBaseUS",nm9StartNs/1000ULL,64);
        setProperty("UniXNUConfirmedHz",0ULL,32);
        UNIXNU_FIX_LOG("Stage-2","Brightness","KTZ8866 initial=%d max=%u nits=%u",cur,kMaxLevel,kMaxNits);
        publishCalibration();
        publishLevel(level);
        setName("backlight");
        registerService();
        opd2404_backlight_service_stats[0] = impersonated ? 4 : 3;
        return true;
    }

    IOReturn setProperties(OSObject *properties) override {
        OSDictionary *dict = OSDynamicCast(OSDictionary, properties);
        if (!dict) return kIOReturnBadArgument;

        if (auto *key=dict->getObject("UniXNURefreshHz")) {
            auto *value=OSDynamicCast(OSNumber,key);
            if (!value || dict->getCount()!=1) return kIOReturnBadArgument;
            const uint64_t hz=value->unsigned64BitValue();
            if (hz!=60 && hz!=120 && hz!=144) return kIOReturnUnsupported;
            if (__atomic_exchange_n(&refreshBusy,1u,__ATOMIC_ACQUIRE)) return kIOReturnBusy;
            unsigned confirmed=0;
            IOReturn rc=kIOReturnNoMemory;
            if (setProperty("UniXNUConfirmedHz",0ULL,32)) {
                rc=opd2404_panel_apply_hz(unsigned(hz),&confirmed);
                if (confirmed && !setProperty("UniXNUConfirmedHz",confirmed,32)) rc=kIOReturnNoMemory;
            }
            __atomic_store_n(&refreshBusy,0u,__ATOMIC_RELEASE);
            if (rc && !confirmed) UNIXNU_FIX_FALLBACK("Stage-2","Refresh","control",
                "request=%u unconfirmed rc=%x",unsigned(hz),unsigned(rc));
            return rc;
        }
        uint32_t goal=0, ms=0;
        int32_t raw=0;
        unsigned kind=0;
        __atomic_fetch_add(&cai_bl_calls,1u,__ATOMIC_RELAXED);
        if (!caiBrightness(dict,goal,ms,raw,kind)) return kIOReturnSuccess;
        if (!caiQueueBrightness(&gRequest,kind,goal,ms)) return kIOReturnSuccess;
        static unsigned seen=0;
        if (!(__atomic_fetch_or(&seen,1u<<kind,__ATOMIC_RELAXED)&(1u<<kind)))
            UNIXNU_FIX_LOG("Stage-R2","Brightness","source=%u raw=%d hw=%u fade_ms=%u",kind,raw,goal,ms);
        __atomic_store_n(&cai_bl_kind,kind,__ATOMIC_RELAXED);
        opd2404_backlight_service_stats[4]=raw;
        opd2404_backlight_service_stats[1] = opd2404_backlight_service_stats[1] + 1;
        opd2404_backlight_service_stats[2] = static_cast<int32_t>(goal);
        opd2404_backlight_service_stats[3] = static_cast<int32_t>(ms);
        
        requestTimer->setTimeoutUS(1);

        return kIOReturnSuccess;
    }
};

#if __has_feature(ptrauth_calls)
PadBacklightService::MetaClass PadBacklightService::gMetaClass;
const OSMetaClass * const PadBacklightService::metaClass = &PadBacklightService::gMetaClass;
const OSMetaClass * const PadBacklightService::superClass = &IOService::gMetaClass;
PadBacklightService::PadBacklightService(const OSMetaClass *meta) : IOService(meta) {}
PadBacklightService::~PadBacklightService() {}
const OSMetaClass *PadBacklightService::getMetaClass() const {
    return __atomic_load_n(&gImpersonating, __ATOMIC_ACQUIRE) && gAppleClass ? gAppleClass : &gMetaClass;
}
OSMetaClassConstructorInit(PadBacklightService, IOService, )
OSDefineDefaultStructors(PadBacklightService, IOService)
#else
OSDefineMetaClassAndStructors(PadBacklightService, IOService)
#endif

// The built-in backlight service is retained for the life of the platform.
static PadBacklightService *caiBacklight;
extern "C" IOReturn caiFramebufferBrightness(OSNumber *level) {
    auto *svc=__atomic_load_n(&caiBacklight,__ATOMIC_ACQUIRE);
    if (!svc || svc->isInactive()) return kIOReturnUnsupported;
    auto *request=OSDictionary::withCapacity(1);
    if (!request) return kIOReturnNoMemory;
    IOReturn rc=request->setObject("IOMFBBrightnessLevel",level) ?
        svc->setProperties(request) : kIOReturnNoMemory;
    request->release();
    return rc;
}

extern "C" void opd2404_backlight_service_start(void) {
    opd2404_backlight_service_stats[0] = 1;
    PadBacklightService *svc = OSTypeAlloc(PadBacklightService);
    if (!svc || !svc->init() || !svc->attach(IOService::getPlatform()) || !svc->startBacklightService()) {
        if (svc) svc->release();
        opd2404_backlight_service_stats[0] = -3;
        return;
    }
    __atomic_store_n(&caiBacklight,svc,__ATOMIC_RELEASE);
}
