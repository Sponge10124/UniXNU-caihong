// SPDX-License-Identifier: BSD-2-Clause-Patent
// OPD2404, stock KTZ8866 master and secondary on QUP1 SE6 (0xa98000) and SE2 (0xa88000).
// Supports both display sleep/wake power transitions and real-time 11-bit brightness control (0..2047).
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLocks.h>
#if defined(OPD_RUNTIME_017)
#include <sys/errno.h>
#endif
#include <libkern/c++/OSSharedPtr.h>
#include "GeniI2c.h"
#include "PadBacklightMap.inc"

extern "C" volatile int32_t opd2404_backlight_service_stats[8] __attribute__((weak_import));
extern "C" { volatile uint32_t opd2404_backlight_power_epoch = 0u; }

namespace {
struct Engine {
    uint32_t branch, firmware, interface, clock, scl, status, dma, tx, rx, gsi, pins[2], level, original, failure, irq;
};
struct Handoff {
    uint32_t before, held, after;
    int result;
    unsigned on, sleeps, wakes, pending, sets;
    uint32_t currentLevel;
    Engine engine[2];
};
Handoff handoff;
IOLock *reportLock;
unsigned sleeps, wakes, levelSets;
bool panelOff = false;

IOLock *ensureLock() {
    IOLock *lock = __atomic_load_n(&reportLock, __ATOMIC_ACQUIRE);
    if (lock) return lock;
    IOLock *fresh = IOLockAlloc();
    if (!fresh) return nullptr;
    IOLock *expected = nullptr;
    if (!__atomic_compare_exchange_n(&reportLock, &expected, fresh, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        IOLockFree(fresh);
        return expected;
    }
    return fresh;
}

OSSharedPtr<IOMemoryMap> mapRegisters(uint64_t address, size_t size, bool writable = false) {
    OSSharedPtr<IOMemoryDescriptor> desc(IOMemoryDescriptor::withPhysicalAddress(address, size,
        writable ? kIODirectionInOut : kIODirectionIn), OSNoRetain);
    return OSSharedPtr<IOMemoryMap>(desc ? desc->map(kIOMapInhibitCache |
        (writable ? 0 : kIOMapReadOnly)) : nullptr, OSNoRetain);
}


// Poll the shared GENI transfer state machine. Keep the external IRQ line
// masked until firmware configuration has been restored.
struct Bus {
    GeniI2c i2c;
    volatile uint32_t *base;
    uint32_t saved[11];
    bool configured;
    uint32_t failure, irq;
};
constexpr unsigned savedRegisters[] = {GENI_DMA_MODE, GENI_TX_PACK0, GENI_TX_PACK1, GENI_RX_PACK0,
    GENI_RX_PACK1, GENI_BYTE_GRAN, GENI_TX_WATERMARK, GENI_TX_LEN, GENI_RX_LEN, GENI_M_IRQ_EN, GENI_SE_IRQ_EN};
static_assert(sizeof(Bus::saved) == sizeof(savedRegisters), "GENI handoff register count");
uint32_t readBus(void *ctx, uint32_t offset) {
    return static_cast<Bus *>(ctx)->base[offset / 4];
}
void writeBus(Bus &bus, unsigned offset, uint32_t value) {
    bus.base[offset / 4] = value;
    __asm__ volatile("dsb sy" ::: "memory");
}
void pollWrite(void *ctx, uint32_t offset, uint32_t value) {
    auto &bus = *static_cast<Bus *>(ctx);
    writeBus(bus, offset, offset == GENI_SE_IRQ_EN ? value & ~GENI_SE_M_IRQ_EN : value);
}
bool prepareBus(Bus &bus) {
    for (unsigned i = 0; i < sizeof(savedRegisters) / sizeof(*savedRegisters); ++i)
        bus.saved[i] = readBus(&bus, savedRegisters[i]);
    writeBus(bus, GENI_SE_IRQ_EN, readBus(&bus, GENI_SE_IRQ_EN) & ~GENI_SE_M_IRQ_EN);
    bus.configured = true;
    GeniIo io{readBus, pollWrite, &bus};
    return geni_i2c_prepare(&bus.i2c, &io, 0x11, nullptr) == 0;
}
void releaseBus(Bus &bus) {
    if (!bus.configured) return;
    for (unsigned i = 0; i < sizeof(savedRegisters) / sizeof(*savedRegisters); ++i)
        writeBus(bus, savedRegisters[i], bus.saved[i]);
}
bool transfer(Bus &bus, uint8_t reg, uint8_t &value, bool write) {
    if (readBus(&bus, 0x40) & 0x1001u) return false;
    int rc = write ? geni_i2c_start_write(&bus.i2c, reg, value) : geni_i2c_start_read(&bus.i2c, reg);
    if (rc) return false;
    int result = GeniPending;
    for (unsigned phase = 0; phase < 3 && result == GeniPending; ++phase) {
        for (unsigned i = 0; i < 100 && result == GeniPending; ++i) {
            result = geni_i2c_poll(&bus.i2c);
            if (result == GeniPending) IODelay(20);
        }
        if (result == GeniPending) result = geni_i2c_timeout(&bus.i2c);
    }
    if (result != GeniDone) {
        if (!bus.failure) {
            bus.failure = (write ? 0x10000u : 0u) | (uint32_t(reg) << 8) | bus.i2c.error;
            bus.irq = bus.i2c.error_status;
        }
        return false;
    }
    if (!write) value = bus.i2c.data;
    return true;
}
constexpr uint8_t brightnessRegs[] = {0x04, 0x05, 0x08};
struct Levels { uint8_t value[3][2]; };
Levels awake;
bool awakeKnown = false;
bool restoreNeeded = false;
bool icConfigured = false;
uint32_t lastLogicalLevel = 0;
bool lastLogicalValid = false;

uint32_t mapLogicalToHw(uint32_t level) {
    if (level > 2047u) level = 2047u;
    return kKtz8866BacklightMap[level];
}

uint32_t mapHwToLogical(uint32_t hwReg) {
    if (hwReg == 0u) return 0u;
    if (hwReg >= kKtz8866BacklightMap[2047]) return 2047u;
    if (lastLogicalValid && kKtz8866BacklightMap[lastLogicalLevel] == hwReg) {
        return lastLogicalLevel;
    }
    uint32_t lo = 1u, hi = 2047u;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2u;
        if (kKtz8866BacklightMap[mid] < hwReg) lo = mid + 1u;
        else hi = mid;
    }
    if (lo > 1u && (kKtz8866BacklightMap[lo] - hwReg) > (hwReg - kKtz8866BacklightMap[lo - 1u])) {
        return lo - 1u;
    }
    return lo;
}

bool ensureKtz8866Config(Bus (&buses)[2], bool force) {
    if (icConfigured && !force) return true;
    // Match stock Android OPD2404 leds_ktz8866.c bl_ic_ktz8866_enable():
    // 0x02=0xD3 (OVP 34V, exponential dimming, PWM disabled),
    // 0x11=0x37 (4.7uH, 2.5A limit), 0x14=0x44 (ramp), 0x15=0xF8 (30.0mA/CH).
    static constexpr struct { uint8_t reg, val; } kInitRegs[] = {
        {0x02, 0xD3},
        {0x11, 0x37},
        {0x14, 0x44},
        {0x15, 0xF8},
    };
    bool ok = true;
    for (const auto &cfg : kInitRegs) {
        for (unsigned i = 0; i < 2; ++i) {
            uint8_t v = cfg.val;
            ok &= transfer(buses[i], cfg.reg, v, true);
        }
    }
    if (ok) icConfigured = true;
    return ok;
}

uint32_t unpackLevel(const Levels &levels, unsigned i) {
    return (uint32_t(levels.value[1][i]) << 3) | (uint32_t(levels.value[0][i]) & 7u);
}
void fillLevel(Levels &out, uint32_t level, uint8_t enReg) {
    if (level > 2047u) level = 2047u;
    for (unsigned i = 0; i < 2; ++i) {
        out.value[0][i] = static_cast<uint8_t>(level & 7u);
        out.value[1][i] = static_cast<uint8_t>((level >> 3) & 0xffu);
        out.value[2][i] = level ? enReg : 0u;
    }
}
bool readLevels(Bus (&buses)[2], Levels &out) {
    for (unsigned r = 0; r < 3; ++r)
        for (unsigned i = 0; i < 2; ++i)
            if (!transfer(buses[i], brightnessRegs[r], out.value[r][i], false)) return false;
    return true;
}
uint32_t packed(const Levels &levels, unsigned i) {
    return (uint32_t(levels.value[2][i]) << 16) | (uint32_t(levels.value[1][i]) << 8) | levels.value[0][i];
}
bool program(Bus (&buses)[2], const Levels &desired, bool waking, bool writeEnable, Handoff &state,
             bool delayEnable = true, bool verifyReadback = true) {
    bool ok = true;
    const unsigned regCount = writeEnable ? 3u : 2u;
    for (unsigned r = 0; r < regCount; ++r) {
        if (waking && delayEnable && r == 2) IOSleep(20);
        for (unsigned i = 0; i < 2; ++i) {
            uint8_t value = desired.value[r][i];
            bool done = transfer(buses[i], brightnessRegs[r], value, true);
            if (!done && !waking) return false;
            ok &= done;
        }
    }
    if (!verifyReadback) {
        for (unsigned i = 0; i < 2; ++i) state.engine[i].level = packed(desired, i);
        state.currentLevel = mapHwToLogical(unpackLevel(desired, 0));
        return ok;
    }
    Levels after{};
    if (!readLevels(buses, after)) return false;
    for (unsigned i = 0; i < 2; ++i) state.engine[i].level = packed(after, i);
    state.currentLevel = mapHwToLogical(unpackLevel(after, 0));
    return ok && memcmp(&after, &desired, sizeof(after)) == 0;
}

// v520: Persist and cache the 7 MMIO register windows on first use (eliminates 7x map/unmap per step!)
struct CachedMmio {
    IOMemoryMap *votes = nullptr;
    IOMemoryMap *wrapper = nullptr;
    IOMemoryMap *branches = nullptr;
    IOMemoryMap *engines[2] = {};
    IOMemoryMap *pins[2] = {};
    bool ready = false;
};
CachedMmio gMmio;

bool ensureMmio() {
    if (gMmio.ready) return true;
    auto retainRaw = [](uint64_t addr, size_t sz, bool writable) -> IOMemoryMap * {
        OSSharedPtr<IOMemoryMap> m = mapRegisters(addr, sz, writable);
        if (!m) return nullptr;
        IOMemoryMap *raw = m.get();
        raw->retain();
        return raw;
    };
    gMmio.votes = retainRaw(0x152000, 0x1000, true);
    gMmio.wrapper = retainRaw(0x123000, 0x1000, false);
    gMmio.branches = retainRaw(0x118000, 0x1000, false);
    constexpr uint32_t kEngAddr[2] = {0xa98000, 0xa88000};
    constexpr uint32_t kPinBase[2] = {0xf138000, 0xf128000};
    for (unsigned i = 0; i < 2; ++i) {
        gMmio.engines[i] = retainRaw(kEngAddr[i], 0x4000, true);
        gMmio.pins[i] = retainRaw(kPinBase[i], 0x2000, false);
    }
    gMmio.ready = gMmio.votes && gMmio.wrapper && gMmio.branches &&
                  gMmio.engines[0] && gMmio.engines[1] && gMmio.pins[0] && gMmio.pins[1];
    return gMmio.ready;
}
inline uint32_t regPtr(IOMemoryMap *map, unsigned offset) {
    return *reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress() + offset);
}
inline void votePtr(IOMemoryMap *map, uint32_t value) {
    *reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress() + 8) = value;
    __asm__ volatile("dsb sy" ::: "memory");
}

enum OpKind { kOpPowerOff, kOpPowerOn, kOpPowerOnRestore, kOpReadLevel, kOpSetLevel, kOpSetHwLevel };

int executeOp(Handoff &state, OpKind op, uint32_t requestedLevel, int32_t *outLevel) {
    if (!ensureMmio()) return -12;
    IOMemoryMap *votes = gMmio.votes;
    IOMemoryMap *wrapper = gMmio.wrapper;
    IOMemoryMap *branches = gMmio.branches;
    constexpr uint32_t common = 0xfu << 18, serial = (1u << 28) | (1u << 24);
    state.before = regPtr(votes, 8);
    if (state.before == UINT32_MAX || (state.before & common) != common) return -19;
    const unsigned commonOffsets[] = {0x154, 0x144, 0x13c, 0x140};
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t v = regPtr(wrapper, commonOffsets[i]);
        if (v == UINT32_MAX || ((v >> 31) && !(i >= 2 && (v & 2)))) return -19;
    }
    const uint32_t added = serial & ~state.before;
    if (added) votePtr(votes, regPtr(votes, 8) | added);
    state.held = regPtr(votes, 8);
    int result = -110;
    for (unsigned i = 0; i < 25; ++i) {
        state.engine[0].branch = regPtr(branches, 0x62c);
        state.engine[1].branch = regPtr(branches, 0x274);
        if ((state.held & serial) == serial && !(state.engine[0].branch >> 31) &&
            !(state.engine[1].branch >> 31)) {
            result = 0;
            break;
        }
        IODelay(40);
    }
    Bus buses[2]{};
    if (!result) for (unsigned i = 0; i < 2; ++i) {
        IOMemoryMap *engine = gMmio.engines[i];
        IOMemoryMap *pinMap = gMmio.pins[i];
        buses[i].base = reinterpret_cast<volatile uint32_t *>(engine->getVirtualAddress());
        auto &s = state.engine[i];
        s.firmware = regPtr(engine, GENI_FW_REVISION);
        s.interface = regPtr(engine, GENI_IF_DISABLE);
        s.clock = regPtr(engine, GENI_CLK_CFG);
        s.scl = regPtr(engine, GENI_SCL_COUNTERS);
        s.status = regPtr(engine, 0x40);
        s.dma = regPtr(engine, GENI_DMA_MODE);
        s.tx = regPtr(engine, GENI_TX_FIFO_STATUS);
        s.rx = regPtr(engine, GENI_RX_FIFO_STATUS);
        s.gsi = regPtr(engine, 0xe18);
        for (unsigned pin = 0; pin < 2; ++pin)
            s.pins[pin] = regPtr(pinMap, 0x1000 * pin);
    }
    for (unsigned i = 0; !result && i < 2; ++i) {
        const auto &e = state.engine[i];
        if ((e.firmware >> 8 & 0xffu) != GENI_PROTO_I2C || e.interface || !(e.clock & 1u) ||
            !e.scl || (e.status & 0x1001u) || e.dma || e.gsi ||
            GENI_TX_FIFO_WORDS(e.tx) || GENI_RX_FIFO_WORDS(e.rx)) result = -95;
        for (auto cfg : e.pins) if (((cfg >> 2) & 15) != 1) result = -16;
    }
    if (!result) {
        if (!prepareBus(buses[0]) || !prepareBus(buses[1])) {
            result = -19;
        } else {
            if (!awakeKnown) {
                Levels current{};
                if (!readLevels(buses, current)) {
                    result = -6;
                } else {
                    for (unsigned i = 0; i < 2; ++i) state.engine[i].level = packed(current, i);
                    const uint32_t initHw = unpackLevel(current, 0);
                    state.currentLevel = mapHwToLogical(initHw);
                    if (current.value[0][0] <= 7 && current.value[0][1] <= 7 &&
                        (current.value[0][0] | current.value[1][0]) &&
                        current.value[2][0] == 0x4f && current.value[2][1] == 0x4f) {
                        awake = current;
                        awakeKnown = true;
                        lastLogicalLevel = state.currentLevel;
                        lastLogicalValid = true;
                    } else if (op == kOpPowerOff || op == kOpPowerOn) {
                        // Fall back to safe default awake state instead of failing power PM
                        // if brightness was adjusted before the first display sleep cycle.
                        const uint32_t lvl = state.currentLevel ? state.currentLevel : 913u;
                        fillLevel(awake, mapLogicalToHw(lvl), 0x4fu);
                        awakeKnown = true;
                    }
                }
            }
            if (!result) {
                for (unsigned i = 0; i < 2; ++i) state.engine[i].original = packed(awake, i);
                if (op == kOpReadLevel) {
                    Levels cur{};
                    if (!readLevels(buses, cur)) {
                        result = -6;
                    } else {
                        for (unsigned i = 0; i < 2; ++i) state.engine[i].level = packed(cur, i);
                        state.currentLevel = mapHwToLogical(unpackLevel(cur, 0));
                        if (outLevel) *outLevel = static_cast<int32_t>(state.currentLevel);
                    }
                } else if (op == kOpSetLevel || op == kOpSetHwLevel) {
                    const bool isDirectHw = (op == kOpSetHwLevel);
                    const uint32_t clamped = requestedLevel > 2047u ? 2047u : requestedLevel;
                    const uint32_t hwReg = isDirectHw ? clamped : mapLogicalToHw(clamped);
                    const uint32_t logicalEq = isDirectHw ? mapHwToLogical(hwReg) : clamped;
                    const uint8_t enReg = awakeKnown ? awake.value[2][0] : 0x4fu;
                    Levels desired{};
                    fillLevel(desired, hwReg, enReg);
                    if (hwReg > 0u) {
                        awake = desired;
                        awakeKnown = true;
                    }
                    lastLogicalLevel = logicalEq;
                    lastLogicalValid = true;
                    if (!panelOff) {
                        if (hwReg == 0u && restoreNeeded) {
                            state.currentLevel = 0u;
                            ++levelSets;
                            if (outLevel) *outLevel = 0;
                            result = 0;
                        } else {
                            const bool needWake = (hwReg > 0u) && restoreNeeded;
                            const bool writeEnable = needWake || (hwReg == 0u);
                            if (hwReg > 0u) (void)ensureKtz8866Config(buses, false);
                            // v520: Skip 6 redundant I2C readbacks on steady-state slider/fade steps
                            // (only verify readback on wake or power-off transitions), cutting I2C stall 60%.
                            const bool verifyRb = writeEnable;
                            if (program(buses, desired, needWake, writeEnable, state, false, verifyRb)) {
                                if (hwReg > 0u) restoreNeeded = false;
                                else { restoreNeeded = true; icConfigured = false; }
                                state.currentLevel = logicalEq;
                                ++levelSets;
                                if (outLevel) *outLevel = static_cast<int32_t>(isDirectHw ? hwReg : logicalEq);
                            } else {
                                result = -121;
                            }
                        }
                    } else if (outLevel) {
                        *outLevel = static_cast<int32_t>(isDirectHw ? hwReg : logicalEq);
                    }
                } else if (op == kOpPowerOff) {
                    restoreNeeded = true;
                    panelOff = true;
                    icConfigured = false;
                    Levels dark{};
                    if (program(buses, dark, false, true, state, false)) {
                        ++sleeps;
                        __atomic_fetch_add(&opd2404_backlight_power_epoch, 1u, __ATOMIC_RELEASE);
                        result = 0;
                    } else {
                        (void)ensureKtz8866Config(buses, true);
                        bool restored = program(buses, awake, true, true, state, true);
                        if (restored) { restoreNeeded = false; panelOff = false; }
                        result = restored ? -5 : -121;
                    }
                } else if (op == kOpPowerOn || op == kOpPowerOnRestore) {
                    panelOff = false;
                    (void)ensureKtz8866Config(buses, true);
                    // On normal display wake, whenever CoreBrightness owns AppleARMBacklight
                    // (stage >= 4 and >= 1 request processed), ALWAYS stay dark until
                    // CoreBrightness drives the smooth wake ramp — immune to CA withholding
                    // lock's final nits=0 until the next wake (10/11 locks in v513).
                    // Only kOpPowerOnRestore (padColdReset / sleep-failure rollback) restores immediately.
                    const bool cbOwnsWake = (op == kOpPowerOn) &&
                        (&opd2404_backlight_service_stats &&
                         __atomic_load_n(&opd2404_backlight_service_stats[0], __ATOMIC_ACQUIRE) >= 4 &&
                         __atomic_load_n(&opd2404_backlight_service_stats[1], __ATOMIC_ACQUIRE) > 0);
                    if (cbOwnsWake) {
                        restoreNeeded = true;
                        ++wakes;
                        __atomic_fetch_add(&opd2404_backlight_power_epoch, 1u, __ATOMIC_RELEASE);
                        result = 0;
                    } else {
                        bool restored = program(buses, awake, true, true, state, true);
                        if (restored) {
                            restoreNeeded = false;
                            ++wakes;
                            __atomic_fetch_add(&opd2404_backlight_power_epoch, 1u, __ATOMIC_RELEASE);
                            result = 0;
                        } else {
                            result = -121;
                        }
                    }
                }
            }
            for (unsigned i = 0; i < 2; ++i) {
                state.engine[i].failure = buses[i].failure;
                state.engine[i].irq = buses[i].irq;
                releaseBus(buses[i]);
            }
        }
    }
    if (added) votePtr(votes, regPtr(votes, 8) & ~added);
    state.after = regPtr(votes, 8);
    return result;
}
} // namespace

static bool opd2404_backlight_power_impl(bool on, bool forceRestore) {
    IOLock *lock = ensureLock();
    if (!lock) return !restoreNeeded;
    IOLockLock(lock);
    if (on && !restoreNeeded && !panelOff) {
        IOLockUnlock(lock);
        return true;
    }
    Handoff sample{};
    const OpKind op = on ? (forceRestore ? kOpPowerOnRestore : kOpPowerOn) : kOpPowerOff;
    sample.result = executeOp(sample, op, 0, nullptr);
    sample.on = on ? 1u : 0u;
    sample.sleeps = sleeps;
    sample.wakes = wakes;
    sample.sets = levelSets;
    sample.pending = restoreNeeded ? 1u : 0u;
    handoff = sample;
    const bool ok = !on || sample.result == 0;
    IOLockUnlock(lock);
    return ok;
}

extern "C" bool opd2404_backlight_power(bool on) {
    return opd2404_backlight_power_impl(on, false);
}

extern "C" bool opd2404_backlight_power_restore(bool on) {
    return opd2404_backlight_power_impl(on, true);
}

extern "C" int opd2404_backlight_get_level(int32_t *outLevel) {
    if (!outLevel) return -22;
    IOLock *lock = ensureLock();
    if (!lock) return -12;
    IOLockLock(lock);
    Handoff sample{};
    int32_t level = 0;
    sample.result = executeOp(sample, kOpReadLevel, 0, &level);
    sample.on = panelOff ? 0u : 1u;
    sample.sleeps = sleeps;
    sample.wakes = wakes;
    sample.sets = levelSets;
    sample.pending = restoreNeeded ? 1u : 0u;
    if (!sample.result) {
        handoff = sample;
        *outLevel = level;
    }
    IOLockUnlock(lock);
    return sample.result;
}

extern "C" int opd2404_backlight_set_level(uint32_t level) {
    if (level > 2047u) level = 2047u;
    IOLock *lock = ensureLock();
    if (!lock) return -12;
    IOLockLock(lock);
    Handoff sample{};
    int32_t readback = 0;
    sample.result = executeOp(sample, kOpSetLevel, level, &readback);
    sample.on = panelOff ? 0u : 1u;
    sample.sleeps = sleeps;
    sample.wakes = wakes;
    sample.sets = levelSets;
    sample.pending = restoreNeeded ? 1u : 0u;
    handoff = sample;
    IOLockUnlock(lock);
    return sample.result;
}

static int setHardwareLevel(uint32_t hwReg, [[maybe_unused]] const uint32_t *fadeEpoch) {
    if (hwReg > 2047u) hwReg = 2047u;
    IOLock *lock = ensureLock();
    if (!lock) return -12;
    IOLockLock(lock);
#if defined(OPD_RUNTIME_017)
    // PM and the backlight timer use different work loops. Recheck under
    // the PM bus lock, before executeOp can update the saved wake level.
    if (fadeEpoch && (panelOff ||
        __atomic_load_n(&opd2404_backlight_power_epoch, __ATOMIC_ACQUIRE) != *fadeEpoch)) {
        IOLockUnlock(lock);
        return -ECANCELED;
    }
#endif
    Handoff sample{};
    int32_t readback = 0;
    sample.result = executeOp(sample, kOpSetHwLevel, hwReg, &readback);
    sample.on = panelOff ? 0u : 1u;
    sample.sleeps = sleeps;
    sample.wakes = wakes;
    sample.sets = levelSets;
    sample.pending = restoreNeeded ? 1u : 0u;
    handoff = sample;
    IOLockUnlock(lock);
    return sample.result;
}

extern "C" int opd2404_backlight_set_hw_level(uint32_t hwReg) {
    return setHardwareLevel(hwReg, nullptr);
}

#if defined(OPD_RUNTIME_017)
extern "C" int opd2404_backlight_set_sleep_level(uint32_t hwReg, uint32_t epoch) {
    return setHardwareLevel(hwReg, &epoch);
}
#if defined(OPD_RUNTIME_018) && OPD_RUNTIME_018
// A normal CoreBrightness wake leaves the LEDs dark until the first
// brightness request. A rollback may instead have restored the saved level.
extern "C" bool opd2404_backlight_dark_wake(uint32_t epoch) {
    IOLock *lock = ensureLock();
    if (!lock) return false;
    IOLockLock(lock);
    const bool dark = !panelOff && restoreNeeded &&
        __atomic_load_n(&opd2404_backlight_power_epoch, __ATOMIC_ACQUIRE) == epoch;
    IOLockUnlock(lock);
    return dark;
}
#endif
#endif

extern "C" int opd2404_backlight_get_hw_level(int32_t *outHwReg) {
    if (!outHwReg) return -22;
    int32_t logical = 0;
    int rc = opd2404_backlight_get_level(&logical);
    if (!rc) *outHwReg = static_cast<int32_t>(mapLogicalToHw(logical < 0 ? 0u : static_cast<uint32_t>(logical)));
    return rc;
}

extern "C" int opd2404_backlight_step(int32_t direction) {
    // When native macOS AppleARMBacklight service (stage 4) is active, macOS handles
    // HID Consumer 0x006f/0x0070 natively via corebrightnessd -> PadBacklightService.
    // Stepping KTZ8866 directly here as well causes a double-write brightness flicker.
    if (&opd2404_backlight_service_stats &&
        __atomic_load_n(&opd2404_backlight_service_stats[0], __ATOMIC_ACQUIRE) >= 4) {
        return 0;
    }
    // 16 Android-aligned perceptual steps across logical bl_lvl range (2..1798)
    static const uint16_t kSteps[] = {
        2, 122, 242, 361, 481, 601, 720, 840,
        960, 1080, 1199, 1319, 1439, 1558, 1678, 1798
    };
    constexpr unsigned kCount = sizeof(kSteps) / sizeof(kSteps[0]);
    int32_t cur = 0;
    int rc = opd2404_backlight_get_level(&cur);
    if (rc) return rc;
    unsigned idx = 0;
    uint32_t bestDiff = UINT32_MAX;
    for (unsigned i = 0; i < kCount; ++i) {
        const uint32_t diff = cur >= kSteps[i] ? static_cast<uint32_t>(cur - kSteps[i])
                                               : static_cast<uint32_t>(kSteps[i] - cur);
        if (diff < bestDiff) { bestDiff = diff; idx = i; }
    }
    if (direction > 0 && idx + 1u < kCount) ++idx;
    else if (direction < 0 && idx > 0u) --idx;
    return opd2404_backlight_set_level(kSteps[idx]);
}

extern "C" unsigned opd2404_backlight_report(char *out, size_t room) {
    auto *lock = __atomic_load_n(&reportLock, __ATOMIC_ACQUIRE);
    if (!lock) return 0;
    IOLockLock(lock);
    auto s = handoff;
    IOLockUnlock(lock);
    if (!s.before && !s.result) return 0;
    unsigned used = 0;
    for (unsigned i = 0; i < 2; ++i) {
        const auto &e = s.engine[i];
        int n = snprintf(out + used, room - used,
            "OPD2404 backlight: se=%u result=%d cur=%u votes=%x/%x/%x branch=%x fw=%x if=%x clk=%x scl=%x status=%x dma=%x tx=%x rx=%x gsi=%x pins=%x/%x original=%x level=%x on=%u sleeps=%u wakes=%u sets=%u pending=%u failure=%x irq=%x\n",
            i ? 2 : 6, s.result, s.currentLevel, s.before, s.held, s.after, e.branch, e.firmware,
            e.interface, e.clock, e.scl, e.status, e.dma, e.tx, e.rx, e.gsi, e.pins[0], e.pins[1], e.original, e.level, s.on, s.sleeps, s.wakes, s.sets, s.pending, e.failure, e.irq);
        if (n < 0 || static_cast<size_t>(n) >= room - used) break;
        used += static_cast<unsigned>(n);
    }
    if (&opd2404_backlight_service_stats && used + 64 < room) {
        int n = snprintf(out + used, room - used,
            "OPD2404 backlight-svc: stage=%d reqs=%d last=%d fade=%d nits=%#x rc=%d writes=%d init=%d\n",
            opd2404_backlight_service_stats[0], opd2404_backlight_service_stats[1],
            opd2404_backlight_service_stats[2], opd2404_backlight_service_stats[3],
            static_cast<unsigned>(opd2404_backlight_service_stats[4]),
            opd2404_backlight_service_stats[5], opd2404_backlight_service_stats[6],
            opd2404_backlight_service_stats[7]);
        if (n > 0 && static_cast<size_t>(n) < room - used) used += static_cast<unsigned>(n);
    }
    return used;
}
