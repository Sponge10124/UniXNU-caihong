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

extern kmod_info_t g_kernel_kmod_info;
extern "C" int opd2404_backlight_get_level(int32_t *outLevel);
extern "C" int opd2404_backlight_set_level(uint32_t level);
extern "C" int opd2404_backlight_get_hw_level(int32_t *outHwReg);
extern "C" int opd2404_backlight_set_hw_level(uint32_t hwReg);
extern "C" volatile uint32_t opd2404_backlight_power_epoch __attribute__((weak_import));
#if defined(OPD_RUNTIME_017)
extern "C" int opd2404_backlight_set_sleep_level(uint32_t hwReg, uint32_t epoch);
#if defined(OPD_RUNTIME_018) && OPD_RUNTIME_018
extern "C" bool opd2404_backlight_dark_wake(uint32_t epoch);
#endif
#endif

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
constexpr uint32_t kMaxLevel = 2047u;
constexpr uint32_t kAndroidMaxManualLevel = 1919u; // KTZ8866 direct 11-bit hwReg at 600.2 nits (bl_lvl=1798)
#if defined(OPD_RUNTIME_025) && OPD_RUNTIME_025
constexpr uint32_t kStepMs = 4u;                   // Build 025: 250 Hz silky brightness stepping
constexpr uint32_t kLockWakeFadeMs025 = 260u;
#else
constexpr uint32_t kStepMs = 8u;                   // v520: 120 Hz smooth brightness stepping
#endif
constexpr uint32_t kMinManualLevel = 135u;

// The slider and the physical controller have distinct ranges. Keep the
// readback inverse of the write mapping, especially across a backboardd restart.
static uint32_t sliderToHardware(uint32_t slider) {
    if (!slider) return 0;
    if (slider >= kMaxLevel) return kAndroidMaxManualLevel;
    return kMinManualLevel + ((slider - 1u) * (kAndroidMaxManualLevel - kMinManualLevel) +
                              (kMaxLevel - 1u) / 2u) / (kMaxLevel - 1u);
}

static uint32_t hardwareToSlider(uint32_t hw) {
    if (!hw) return 0;
    if (hw <= kMinManualLevel) return 1u;
    if (hw >= kAndroidMaxManualLevel) return kMaxLevel;
    constexpr uint32_t range = kAndroidMaxManualLevel - kMinManualLevel;
    return 1u + ((hw - kMinManualLevel) * (kMaxLevel - 1u) + range / 2u) / range;
}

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
        uint32_t clamped = level <= 0 ? 0u : (static_cast<uint32_t>(level) > kMaxLevel ? kMaxLevel : static_cast<uint32_t>(level));
        // Map non-zero Darwin 24 CoreBrightness slider 1..2047 smoothly into KTZ8866 135..1919
        // (keeps low slider visible and caps max at 600 nits instead of 846-nit HBM).
        goal = sliderToHardware(clamped);
        raw = level;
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
#if defined(OPD_RUNTIME_017)
// [15:0] fade duration, [26:16] KTZ level, [58:27] display power generation.
static constexpr unsigned caiEpochShift = 27;
static_assert(kMaxLevel == (1u << (caiEpochShift - 16)) - 1);

static uint32_t caiBacklightEpoch() {
    return &opd2404_backlight_power_epoch
        ? __atomic_load_n(&opd2404_backlight_power_epoch, __ATOMIC_ACQUIRE) : 0u;
}

// The KTZ register is exponential. Interpolate perceived light in the
// calibrated nits domain so a high starting level doesn't collapse at once.
static uint32_t caiSleepStep(uint32_t start, uint64_t elapsed, uint64_t duration) {
    if (elapsed >= duration || !start) return 0;
    if (!elapsed) return start;
#if defined(OPD_RUNTIME_025) && OPD_RUNTIME_025
    // KTZ8866 register 0x02=0xD3 is hardware exponential (+0.32%/LSB), so cubic
    // smoothstep directly in KTZ code space is perceptually silky all the way
    // through 135..1..0 with zero low-end cliff.
    const uint64_t rem = ((duration - elapsed) << 16) / duration;
    const uint64_t rem2 = (rem * rem) >> 16;
    const uint64_t smooth = (rem2 * (3u * 65536u - 2u * rem)) >> 16;
    uint32_t hw = static_cast<uint32_t>((static_cast<uint64_t>(start) * smooth + 32768u) >> 16);
    if (hw == 0u) hw = 1u;
    return hw < start ? hw : start;
#else
    const uint64_t remaining = ((duration - elapsed) << 16) / duration;
    const uint64_t fixed = (nitsForLevel(start) * remaining * remaining) >> 32;
    const uint32_t hw = levelForNits(static_cast<int32_t>(fixed ? fixed : 1u));
    return hw < start ? hw : start;
#endif
}
#endif
#if defined(OPD_RUNTIME_019) && OPD_RUNTIME_019
// One midpoint per coarse untimed update. The KTZ code is exponential,
// so interpolate perceived brightness, not the two register numbers.
// ((sqrt(a)+sqrt(b))/2)^2 = (a+b+2*sqrt(a*b))/4 in 16.16 nits.
static uint32_t caiMidpoint019(uint32_t first, uint32_t last) {
    const uint64_t a = nitsForLevel(first), b = nitsForLevel(last);
    uint64_t rem = a*b, root = 0;
    for (uint64_t bit = 1ull << 50; bit; bit >>= 2) {
        if (rem >= root + bit) {
            rem -= root + bit;
            root = (root >> 1) + bit;
        } else root >>= 1;
    }
    const uint32_t v = levelForNits(static_cast<int32_t>((a+b+2*root+2)/4));
    const uint32_t lo = first < last ? first : last;
    const uint32_t hi = first > last ? first : last;
    return v < lo ? lo : (v > hi ? hi : v);
}
// Count time spent on the two I2C buses against the ramp. Missed ticks
// are skipped, and the last timer targets the actual fade deadline.
static uint32_t caiNextTick019(uint64_t elapsed, uint64_t duration) {
    uint64_t ms = 0;
    nanoseconds_to_absolutetime(NSEC_PER_MSEC, &ms);
    if (!ms || elapsed >= duration) return 1u;
    const uint64_t step = kStepMs * ms;
    const uint64_t delta = step - elapsed % step;
    const uint64_t left = duration - elapsed;
    return static_cast<uint32_t>(((delta < left ? delta : left) + ms - 1) / ms);
}
#endif
static bool caiQueueBrightness(volatile uint64_t *slot,unsigned kind,uint32_t goal,uint32_t ms) {
#if defined(OPD_RUNTIME_017)
#if defined(OPD_RUNTIME_018) && OPD_RUNTIME_018
    const uint64_t epoch = caiBacklightEpoch();
#else
    const uint64_t epoch = goal ? 0 : caiBacklightEpoch();
#endif
#endif
    uint64_t old=__atomic_load_n(slot,__ATOMIC_ACQUIRE);
    do {
        if(kind==5 && (old & caiServiceOwns)) return false;
        if((kind==3 || kind==4) && (old & caiNitsOwns)) return false;
        uint64_t pending=(1ULL<<63) | (uint64_t(goal)<<16) | ms;
#if defined(OPD_RUNTIME_017)
        pending |= epoch << caiEpochShift;
#endif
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
    uint64_t lastRequestAbs = 0;
    uint64_t continuousGapAbs = 0;
    uint32_t lastPowerEpoch = 0;
#if defined(OPD_RUNTIME_017)
    uint32_t sleepEpoch = 0;
    bool falling = false;
#endif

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
        OSDictionary *brightness = OSDictionary::withCapacity(3);
        OSDictionary *parameters = OSDictionary::withCapacity(1);
        OSNumber *min = OSNumber::withNumber(0ULL, 32);
        OSNumber *max = OSNumber::withNumber(static_cast<uint64_t>(kMaxLevel), 32);
        OSNumber *cur = OSNumber::withNumber(static_cast<uint64_t>(hardwareToSlider(value)), 32);
        if (brightness && parameters && min && max && cur) {
            brightness->setObject("min", min);
            brightness->setObject("max", max);
            brightness->setObject("value", cur);
            parameters->setObject("brightness", brightness);
            setProperty("IODisplayParameters", parameters);
        }
        OSSafeReleaseNULL(min);
        OSSafeReleaseNULL(max);
        OSSafeReleaseNULL(cur);
        OSSafeReleaseNULL(brightness);
        OSSafeReleaseNULL(parameters);
        // 22G100 CBSliderCommitTelemetry reads DisplayBrightness as a
        // dictionary. Keep the scalar driver input (16.16) separate.
        const uint32_t fixed = nitsForLevel(value);
        OSDictionary *display = OSDictionary::withCapacity(2);
        OSNumber *nits = OSNumber::withNumber(static_cast<uint64_t>((fixed + 32768u) >> 16), 32);
        if (display && nits && display->setObject("NitsPhysical", nits) && display->setObject("Nits", nits))
            setProperty("DisplayBrightness", display);
        OSSafeReleaseNULL(nits);
        OSSafeReleaseNULL(display);
        setProperty("brightness-nits", static_cast<unsigned long long>(fixed), 32);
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
            // On iPadOS, LminProduct and LmidProduct are plain whole nits (LmaxProduct is 4B 16.16 OSData).
            if (OSNumber *v = OSNumber::withNumber(static_cast<uint64_t>(p.nits), 32)) {
                setProperty(p.key, v);
                v->release();
            }
        }
        OSDictionary *cal = OSDictionary::withCapacity(10);
        if (!cal) return;
        // Product minimum is the slider floor. CoreBrightness also reads
        // the panel minimum during transitions. Expose the first nonzero
        // code of the same sub-minimum interpolation as levelForNits().
#if defined(OPD_RUNTIME_017)
        constexpr uint32_t kPanelMin16 = (kBrightnessCurve[1].macNits16 +
            kBrightnessCurve[1].blLevel / 2u) / kBrightnessCurve[1].blLevel;
#else
        constexpr uint32_t kPanelMin16 = kMinNits << 16;
#endif
        static const struct { const char *key; uint32_t val16; } kFields[] = {
            { "current-for-max-backlight",  20u << 16 },
            { "current-for-mid-backlight",   5u << 16 },
            { "hardware-max-current-limit", 25u << 16 },
            { "lMinProduct", kMinNits << 16 }, { "lMidProduct", kMidNits << 16 }, { "lMaxProduct", kMaxNits << 16 },
            { "lMinPanel",   kPanelMin16 }, { "lMidPanel",   kMidNits << 16 }, { "lMaxPanel",   kMaxNits << 16 },
            { "milliAmps2NitsScaleFactor",  30u << 16 },
        };
        for (const auto &f : kFields) {
            if (OSNumber *n = OSNumber::withNumber(static_cast<uint64_t>(f.val16), 32)) {
                cal->setObject(f.key, n);
                n->release();
            }
        }
        setProperty("backlight-calibration-parameters", cal);
        cal->release();
    }

    bool applyHardwareLevel(uint32_t next, bool forcePublish) {
#if defined(OPD_RUNTIME_018) && OPD_RUNTIME_018
        // Guard both fade directions under the same PM bus lock.
        const int rc = opd2404_backlight_set_sleep_level(next,sleepEpoch);
#elif defined(OPD_RUNTIME_017)
        const int rc = !to ? opd2404_backlight_set_sleep_level(next, sleepEpoch)
                           : opd2404_backlight_set_hw_level(next);
#else
        const int rc = opd2404_backlight_set_hw_level(next);
#endif
        opd2404_backlight_service_stats[5] = rc;
        opd2404_backlight_service_stats[6] = opd2404_backlight_service_stats[6] + 1;
        if (!rc) {
            level = next;
            const uint64_t now = nowAbs();
            if (forcePublish || !publishMinGapAbs || now - lastPublishAbs >= publishMinGapAbs) {
                lastPublishAbs = now;
                publishLevel(next);
            }
        }
        return !rc;
    }

    static void fadeStep(OSObject *owner, IOTimerEventSource *sender) {
        // Static cast because getMetaClass() answers AppleARMBacklight once impersonating.
        PadBacklightService *self = static_cast<PadBacklightService *>(owner);
        if (!self) return;
        const uint64_t elapsed = nowAbs() - self->startTime;
        uint32_t next = self->to;
        if (self->period && elapsed < self->period) {
#if defined(OPD_RUNTIME_017)
            if (!self->to) {
                next = caiSleepStep(self->from, elapsed, self->period);
#if defined(OPD_RUNTIME_018) && OPD_RUNTIME_018
            } else if (!self->from) {
                next = caiSleepStep(self->to, self->period-elapsed, self->period);
#endif
            } else
#endif
            {
                const int64_t delta = static_cast<int64_t>(self->to) - static_cast<int64_t>(self->from);
                next = static_cast<uint32_t>(static_cast<int64_t>(self->from) +
                                             (delta * static_cast<int64_t>(elapsed)) / static_cast<int64_t>(self->period));
            }
        }
        const uint32_t curEpoch = &opd2404_backlight_power_epoch
            ? __atomic_load_n(&opd2404_backlight_power_epoch, __ATOMIC_ACQUIRE) : 0u;
        const bool powerChanged = (curEpoch != self->lastPowerEpoch);
#if defined(OPD_RUNTIME_018) && OPD_RUNTIME_018
        if (self->sleepEpoch != curEpoch) return;
#elif defined(OPD_RUNTIME_017)
        if (!self->to && self->sleepEpoch != curEpoch) return;
#endif
        if (next != self->level || powerChanged || (self->period == 0 && next == 0)) {
            self->lastPowerEpoch = curEpoch;
            [[maybe_unused]] const bool applied = self->applyHardwareLevel(next, next == self->to);
#if defined(OPD_RUNTIME_018) && OPD_RUNTIME_018
            if (!applied) {
                self->period = 0;
                return;
            }
#elif defined(OPD_RUNTIME_017)
            if (!applied && !self->to) {
                self->period = 0;
                return;
            }
#endif
        }
        if (next != self->to && (next == self->level)) {
#if defined(OPD_RUNTIME_019) && OPD_RUNTIME_019
            sender->setTimeoutMS(caiNextTick019(nowAbs()-self->startTime, self->period));
#else
            sender->setTimeoutMS(kStepMs);
#endif
        }
    }

    void beginFade(uint32_t goal, uint32_t ms) {
        const uint64_t now = nowAbs();
        const bool continuous = lastRequestAbs && now - lastRequestAbs <= continuousGapAbs;
#if defined(OPD_RUNTIME_018) && OPD_RUNTIME_018
#if defined(OPD_RUNTIME_019) && OPD_RUNTIME_019
        // Repeated wake targets can arrive faster than an 8 ms timer.
        // For a rising untimed stream, sample the original ramp at the
        // new endpoint without restarting its clock or flashing to full.
        if (goal && !from && to && period && level != to && lastPowerEpoch == sleepEpoch &&
            (goal == to || (!ms && continuous && goal > to && now-startTime < period))) {
            if (goal != to || now-startTime >= period) {
                to = goal;
                lastRequestAbs = now;
                fadeTimer->cancelTimeout();
                fadeStep(this,fadeTimer);
            }
            return;
        }
#else
        // An identical un-timed update must not jump to full brightness
        // on the second frame, or continually restart the first frame.
        if (goal && !ms && goal==to && !from && period && level!=goal &&
            lastPowerEpoch==sleepEpoch) {
            if (now-startTime>=period) {
                fadeTimer->cancelTimeout();
                fadeStep(this,fadeTimer);
            }
            return;
        }
#endif
#endif
#if defined(OPD_RUNTIME_017)
        // Keep native per-frame dimming, and supply a fade for a single
        // unfaded off request even at the 135-register minimum. Never
        // wait for this timer in setAPIPowerState or after PM blanks.
        if (!goal && level) {
            if (!to && period && lastPowerEpoch == sleepEpoch) {
                if (now - startTime >= period) {
                    fadeTimer->cancelTimeout();
                    fadeStep(this, fadeTimer);
                    return;
                }
                uint64_t requested = 0;
                nanoseconds_to_absolutetime(static_cast<uint64_t>(ms) * NSEC_PER_MSEC, &requested);
                // Repeated zero targets may shorten but never restart the fade.
                if (!ms || requested >= period - (now - startTime)) return;
            }
#if defined(OPD_RUNTIME_025) && OPD_RUNTIME_025
            if (!ms && !(continuous && falling)) ms = kLockWakeFadeMs025;
#else
            if (!ms && !(continuous && falling)) ms = 180;
#endif
            IOLog("cai-sleep17: from=%u fade=%u native=%u epoch=%u\n",
                  level, ms, unsigned(continuous && falling), sleepEpoch);
        }
        falling = goal > 0 && (goal < to || (continuous && falling && goal == to));
#endif
        lastRequestAbs = now;
        fadeTimer->cancelTimeout();
        // v516: Guard against single-step un-faded 0<->high jumps (e.g. lock/wake without
        // CoreBrightness 60 Hz ramp) while leaving CoreBrightness's own small ramp steps untouched.
#if defined(OPD_RUNTIME_019) && OPD_RUNTIME_019
        if (!ms && !level && goal && !continuous) {
            IOLog("cai-ramp19: wake=%u epoch=%u\n",goal,sleepEpoch);
        }
        if (!ms && !level && goal && (!continuous || goal > 350u)) {
#elif defined(OPD_RUNTIME_017)
        if (ms == 0u && level == 0u && goal > 350u) {
#else
        if (ms == 0u && ((level == 0u && goal > 350u) || (goal == 0u && level > 350u))) {
#endif
#if defined(OPD_RUNTIME_025) && OPD_RUNTIME_025
            ms = kLockWakeFadeMs025;
#else
            ms = 180u;
#endif
        } else if (!continuous && ms == 0u && level > 0u && goal > 0u) {
            // Only synthesize a ramp for a single jump. A 120 Hz sequence
            // can otherwise keep cancelling its first 8 ms tick.
            const uint32_t diff = (goal > level) ? (goal - level) : (level - goal);
            if (diff > 4u) ms = 32u;
        }
        from = level;
#if defined(OPD_RUNTIME_025) && OPD_RUNTIME_025
        // Smooth 60 Hz untimed CoreBrightness steps across 4 x 4 ms (250 Hz) ticks
        // directly in KTZ8866's exponential register space to eliminate visible stepping.
        if (continuous && !ms && level && goal &&
            (level > goal ? level - goal : goal - level) > 8u) {
            const int32_t step = (static_cast<int32_t>(goal) - static_cast<int32_t>(level)) / 4;
            from = static_cast<uint32_t>(static_cast<int32_t>(level) + step);
            ms = 16u;
        }
#elif defined(OPD_RUNTIME_018) && OPD_RUNTIME_018
        // Split coarse consecutive native updates across the two 8 ms
        // steps. Send the midpoint now so faster inputs cannot starve it.
        if (continuous && !ms && level && goal &&
            (level > goal ? level-goal : goal-level)>16u) {
#if defined(OPD_RUNTIME_019) && OPD_RUNTIME_019
            from = caiMidpoint019(level,goal);
#else
            from = (level+goal)/2u;
#endif
            ms = kStepMs;
        }
#endif
        to = goal;
        startTime = nowAbs();
        nanoseconds_to_absolutetime(static_cast<uint64_t>(ms) * NSEC_PER_MSEC, &period);
        fadeStep(this, fadeTimer);
    }

    static void requestFired(OSObject *owner, IOTimerEventSource *) {
        PadBacklightService *self = static_cast<PadBacklightService *>(owner);
        if (!self) return;
        const uint64_t req = __atomic_fetch_and(&gRequest,caiServiceOwns|caiNitsOwns,__ATOMIC_ACQUIRE);
        if (req >> 63) {
#if defined(OPD_RUNTIME_017)
            const uint32_t goal = static_cast<uint32_t>((req >> 16) & kMaxLevel);
#if defined(OPD_RUNTIME_018) && OPD_RUNTIME_018
            const uint32_t submitted = static_cast<uint32_t>(req >> caiEpochShift);
            const uint32_t epoch = caiBacklightEpoch();
            const bool dark = epoch!=self->lastPowerEpoch && opd2404_backlight_dark_wake(epoch);
            if (submitted != epoch && (!goal || epoch-submitted!=1u || !dark)) return;
            if (dark) {
                self->fadeTimer->cancelTimeout();
                self->period=self->lastRequestAbs=0;
                self->level=self->from=self->to=0;
                self->lastPowerEpoch=epoch;
                self->falling=false;
            }
            self->sleepEpoch=epoch;
#else
            if (!goal) {
                const uint32_t epoch = static_cast<uint32_t>(req >> caiEpochShift);
                if (epoch != caiBacklightEpoch()) return;
                self->sleepEpoch = epoch;
            }
#endif
#else
            const uint32_t goal = static_cast<uint32_t>((req >> 16) & 0xffffu);
#endif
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
        nanoseconds_to_absolutetime(24ULL * NSEC_PER_MSEC, &continuousGapAbs);
        int32_t cur = -1;
        if (opd2404_backlight_get_hw_level(&cur) == 0 && cur >= 0 && cur <= static_cast<int32_t>(kMaxLevel)) {
            level = from = to = static_cast<uint32_t>(cur);
        }
        opd2404_backlight_service_stats[7] = cur;

        uint32_t control = 1u;
        PE_parse_boot_argn("backlight-control", &control, sizeof(control));
        bool impersonated = false;
        if (control == 1u && impersonate()) {
            setProperty("NativeSandboxGrantProcess", "WindowServer,corebrightnessd,backboardd");
            setProperty("backlight-control", true);
            setProperty("built-in", true);
            static const uint8_t kForce = 1u;
            if (OSData *force = OSData::withBytes(&kForce, sizeof(kForce))) {
                setProperty("force-brightness-control", force);
                force->release();
            }
            impersonated = true;
        }
        // Publish complete Darwin 24 CoreBrightness calibration (all 10 required keys in
        // backlight-calibration-parameters + 33-point backlight-marketing-table) so
        // DisplayCreateWithCapabilitiesAndID & _DisplaySliderToLogicalBrightnessInternal succeed.
        publishCalibration();
        setProperty("new-backlight-architecture", kOSBooleanTrue);
        publishLevel(level);
        setName("backlight");
        registerService();
        opd2404_backlight_service_stats[0] = impersonated ? 4 : 3;
        return true;
    }

    IOReturn setProperties(OSObject *properties) override {
        OSDictionary *dict = OSDynamicCast(OSDictionary, properties);
        if (!dict) return kIOReturnBadArgument;

        uint32_t goal=0, ms=0;
        int32_t raw=0;
        unsigned kind=0;
        __atomic_fetch_add(&cai_bl_calls,1u,__ATOMIC_RELAXED);
        if (!caiBrightness(dict,goal,ms,raw,kind)) return kIOReturnSuccess;
        if (!caiQueueBrightness(&gRequest,kind,goal,ms)) return kIOReturnSuccess;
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
