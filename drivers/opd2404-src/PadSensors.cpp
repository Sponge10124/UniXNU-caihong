extern "C" void cai_step(unsigned,int);
extern "C" void cai_motion_sample_at(unsigned,const __INT32_TYPE__ *,unsigned,unsigned);
extern "C" void cai_fusion_sample_at(unsigned,const __INT32_TYPE__ *,const __UINT32_TYPE__ *,unsigned,unsigned,unsigned);
// SPDX-License-Identifier: BSD-2-Clause-Patent
// OPD2404 (SM8650) Sensor Hub & Magnetic Cover driver:
//   1. Direct APSS TLMM GPIO 66 monitor for ROHM bu52053nvx Hall Effect Magnetic Cover Sensor
//      (stock sensor registry bu52053nvx_0.json: dri_irq_num=66, irq_is_chip_pin=1, dual-edge)
//      -> publishes AppleClamshellState & triggers display sleep/wake on lid transitions.
//   2. ADSP "IPCRTR" GLINK QRTR v1 transport (4096 B intents) + QMI Service Locator (0x40:0x101)
//      advertising msm/adsp/{sensor_pd,audio_pd,root_pd,charger_pd}.
//   3. Qualcomm SEE (SNS_CLIENT_SVC = 0x190) QMI + Protobuf client for:
//      - AMS tcs3701 Ambient Light / RGB sensor ("ambient_light")
//      - TDK icm4x607 6-axis IMU ("accel", "gyro")
//      - MEMSIC mmc56x3x 3-axis Magnetometer ("mag")
//      - ROHM bu52053nvx Hall sensor ("hall")
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <libkern/c++/OSSharedPtr.h>
#include <libkern/c++/OSBoolean.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>
#include <string.h>

extern "C" {
typedef void (*Opd2404AdspStateFn)(void *ctx, int up);
typedef void (*Opd2404AdspRxFn)(void *ctx, const uint8_t *data, uint32_t length);
void opd2404_adsp_qrtr_attach(Opd2404AdspStateFn st, Opd2404AdspRxFn rx, void *ctx) __attribute__((weak_import));
constexpr void (*opd2404_adsp_qrtr_set_active)(bool active) = nullptr;
bool opd2404_adsp_qrtr_is_up(void) __attribute__((weak_import));
int opd2404_adsp_qrtr_send(const void *data, uint32_t length) __attribute__((weak_import));
constexpr void (*opd2404_adsp_glink_unknown_names)(char *out, size_t room) = nullptr;
constexpr void (*opd2404_display_sleep_request)(bool sleep) = nullptr;
void opd2404_fastrpc_start(void) __attribute__((weak_import));
int opd2404_fastrpc_stage(void) __attribute__((weak_import));
unsigned opd2404_fastrpc_report(char *out, size_t room) __attribute__((weak_import));
void opd2404_als_hid_update(int32_t mlux) __attribute__((weak_import));
void opd2404_als_hid_stats(uint32_t *started, uint32_t *reports, uint32_t *errors,
                           uint32_t *gets, uint32_t *sets, uint32_t *lastMlux) __attribute__((weak_import));
bool opd2404_gop_asleep(void);
void cai_audio_display_changed(void);
void cai_wifi_display_changed(void);
void cai_cpu_display_changed(void);
void cai_gpu_display_changed(void);
}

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

namespace {

constexpr uint64_t kTlmmBase = 0x0f100000ULL;
constexpr unsigned kHallGpio = 66u; // ROHM bu52053nvx Hall sensor IRQ pin (chip pin 66)

constexpr uint32_t kQrtrHeader = 32u;
constexpr uint32_t kQrtrMaxPkt = 4096u;
constexpr uint32_t kQrtrPortCtrl = 0xfffffffeu;
constexpr uint32_t kQrtrNodeBroadcast = 0xffffffffu;
constexpr uint32_t kLocalNode = 1u;
constexpr uint32_t kLocatorPort = 1u;
constexpr uint32_t kSscClientPort = 2u;

constexpr uint32_t kQrtrData = 1u;
constexpr uint32_t kQrtrHello = 2u;
constexpr uint32_t kQrtrBye = 3u;
constexpr uint32_t kQrtrNewServer = 4u;
constexpr uint32_t kQrtrDelServer = 5u;
constexpr uint32_t kQrtrResumeTx = 7u;
constexpr uint32_t kQrtrNewLookup = 10u;

constexpr uint32_t kServlocService = 0x40u;
constexpr uint32_t kServlocInstance = 0x101u;
constexpr uint16_t kServlocGetDomainList = 0x0021u;

constexpr uint32_t kSscService = 0x190u; // SNS_CLIENT_SVC (400)
constexpr uint16_t kSscMsgReq = 0x0020u;
constexpr uint16_t kSscIndSmall = 0x0021u;
constexpr uint16_t kSscIndLarge = 0x0022u;

constexpr uint64_t kSuidLookupLo = 0xababababababababULL;
constexpr uint64_t kSuidLookupHi = 0xababababababababULL;
constexpr uint32_t kSnsSuidReqMsgId = 512u;
constexpr uint32_t kSnsSuidEventMsgId = 768u;
constexpr uint32_t kSnsStdSensorCfgMsgId = 513u;
constexpr uint32_t kSnsStdOnChangeCfgMsgId = 514u;
constexpr uint32_t kSnsStdSensorEventMsgId = 1025u;

constexpr uint32_t kRxRingSlots = 32u;
constexpr uint32_t kMaxRemoteSvcs = 48u;

enum SensorIdx {
    kSensAls = 0,
    kSensAccel = 1,
    kSensGyro = 2,
    kSensMag = 3,
    kSensHall = 4,
    kSensMagCal = 5,
    kSensGameRv = 6,
    kSensRotv = 7,
    kSensCount = 8,
};

const char *const kSensorNames[kSensCount] = {
    "ambient_light",
    "accel",
    "gyro",
    "mag",
    "hall",
    "mag_cal",
    "game_rv",
    "rotv",
};

// Pure-integer IEEE-754 float32 -> signed milli-units (val * 1000) to avoid FP/NEON in kernel paths.
int32_t ieee754ToMilli(uint32_t bits)
{
    const bool neg = (bits >> 31) != 0;
    const int exp = static_cast<int>((bits >> 23) & 0xffu) - 127;
    const uint32_t frac = bits & 0x7fffffu;
    if (exp == 128) return 0; // NaN / Inf
    if (exp == -127 && frac == 0) return 0;
    uint64_t mant = (exp == -127) ? static_cast<uint64_t>(frac) : (static_cast<uint64_t>(frac) | (1ULL << 23));
    int shift = (exp == -127 ? -126 : exp) - 23;
    // Scale mantissa by 1000 before shifting
    uint64_t scaled = mant * 1000ULL;
    uint64_t mag = 0;
    if (shift >= 0) {
        if (shift >= 30) mag = 2000000000ULL;
        else mag = scaled << shift;
    } else {
        const int rshift = -shift;
        if (rshift >= 63) mag = 0;
        else mag = (scaled + (1ULL << (rshift - 1))) >> rshift;
    }
    if (mag > 2000000000ULL) mag = 2000000000ULL;
    const int32_t s = static_cast<int32_t>(mag);
    return neg ? -s : s;
}

inline uint16_t le16(const uint8_t *p) { return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8)); }
inline uint32_t le32(const uint8_t *p) { return static_cast<uint32_t>(le16(p)) | (static_cast<uint32_t>(le16(p + 2)) << 16); }
inline uint64_t le64(const uint8_t *p) { return static_cast<uint64_t>(le32(p)) | (static_cast<uint64_t>(le32(p + 4)) << 32); }
inline void put16(uint8_t *p, uint32_t v) { p[0] = static_cast<uint8_t>(v); p[1] = static_cast<uint8_t>(v >> 8); }
inline void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

uint64_t nowMs()
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000000ULL;
}

struct RxSlot {
    uint32_t len;
    uint8_t data[kQrtrMaxPkt];
};

struct RemoteSvc {
    uint32_t service;
    uint32_t instance;
    uint32_t node;
    uint32_t port;
};

struct MotionBatch {
    bool batched, pending, disabled;
    uint16_t txn;
    unsigned restoreTries;
    uint64_t deadline;
};

struct SensorSlot {
    bool hasSuid;
    bool subSent;
    unsigned failures;
    uint64_t retryMs;
    bool subFallback;
    uint64_t suidLo;
    uint64_t suidHi;
    uint32_t events;
    uint32_t dataCount;
    int32_t valMilli[5]; // up to 5 floats in milli-units
    uint32_t valBits[5]; // raw IEEE-754 float32 bits from SEE
    uint32_t status;
    uint64_t lastMs;
    MotionBatch batch;
};

struct SensorsState {
    OSSharedPtr<IOMemoryMap> hallMap;
    uintptr_t hallVa = 0;
    IOSimpleLock *rxLock = nullptr;

    RxSlot *rxRing = nullptr;
    uint32_t rxHead = 0, rxCount = 0, rxDrops = 0;
    volatile uint32_t linkUpEvent = 0;
    volatile uint32_t linkDownEvent = 0;

    // Direct Hall GPIO 66 state
    uint32_t hallCfg = 0;
    uint32_t hallBootRaw = 1;
    uint32_t hallRaw = 1;
    uint32_t hallStableRaw = 1;
    uint32_t hallDebounce = 0;
    uint32_t hallClosed = 0;
    uint32_t hallChanges = 0;
    volatile int32_t hallSleepEnabled = 1;

    // QRTR state
    uint32_t remoteNode = kQrtrNodeBroadcast;
    bool helloSent = false;
    bool helloReceived = false;
    uint32_t linkUps = 0, linkDowns = 0;
    uint32_t qrtrRx = 0, qrtrData = 0, qrtrBad = 0, qrtrTx = 0, qrtrTxFail = 0, qrtrResumes = 0;
    uint32_t locReqs = 0, locAns = 0;
    uint32_t lookupReqs = 0, lastLookupSvc = 0, lastLookupInst = 0;
    RemoteSvc remote[kMaxRemoteSvcs]{};
    uint32_t remoteCount = 0;

    // SEE (0x190) state
    bool sscFound = false;
    uint32_t sscNode = 0, sscPort = 0;
    uint16_t qmiTxn = 1;
    bool suidQueried = false;
    bool requeriedAfterRpc = false;
    bool useVarintMsgId = false;
    bool triedAltMsgId = false;
    uint64_t suidQueryMs = 0;
    uint32_t sscReqs = 0, sscResps = 0, sscRespErrs = 0, sscInds = 0;
    uint32_t sscLastResp = 0;
    uint64_t sscClientId = 0;
    uint16_t lastIndQmi = 0;
    uint32_t lastIndTlvLen = 0;
    uint32_t lastIndEvtMsgId = 0;
    uint64_t lastIndSuidLo = 0;
    uint32_t regSuidFound = 0;
    uint32_t allSuidCount = 0;
    uint8_t lastIndRaw[24]{};
    uint32_t lastIndRawLen = 0;
    SensorSlot sens[kSensCount]{};

    volatile int32_t stage = 0;
};

SensorsState gSens;
unsigned gSensStarted = 0;

// One consumer, several independent producers. Publish after changing state,
// then check the generation again after registering the XNU wait.
uint32_t sensorEpoch, sensorArmed, poseEpoch;
void signalSensors()
{
    __atomic_add_fetch(&sensorEpoch, 1u, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&sensorArmed, __ATOMIC_SEQ_CST))
        thread_wakeup(event_t(&sensorEpoch));
}

void waitSensors(uint32_t seen, uint32_t ms)
{
    if (!ms || seen != __atomic_load_n(&sensorEpoch, __ATOMIC_SEQ_CST)) return;
    uint64_t deadline;
    clock_interval_to_deadline(ms, kMillisecondScale, &deadline);
    if (assert_wait_deadline(event_t(&sensorEpoch), THREAD_UNINT, deadline) != THREAD_WAITING) return;
    __atomic_store_n(&sensorArmed, 1u, __ATOMIC_SEQ_CST);
    if (seen != __atomic_load_n(&sensorEpoch, __ATOMIC_SEQ_CST))
        clear_wait(current_thread(), THREAD_AWAKENED);
    else
        thread_block(THREAD_CONTINUE_NULL);
    __atomic_store_n(&sensorArmed, 0u, __ATOMIC_SEQ_CST);
}

void onQrtrState(void *, int up)
{
    if (up) __atomic_add_fetch(&gSens.linkUpEvent, 1u, __ATOMIC_RELEASE);
    else __atomic_add_fetch(&gSens.linkDownEvent, 1u, __ATOMIC_RELEASE);
    signalSensors();
}

void onQrtrRx(void *, const uint8_t *data, uint32_t len)
{
    if (!gSens.rxRing || !gSens.rxLock || !data || !len) return;
    IOSimpleLockLock(gSens.rxLock);
    if (gSens.rxCount < kRxRingSlots) {
        auto &slot = gSens.rxRing[(gSens.rxHead + gSens.rxCount) % kRxRingSlots];
        slot.len = len <= kQrtrMaxPkt ? len : kQrtrMaxPkt;
        memcpy(slot.data, data, slot.len);
        gSens.rxCount++;
    } else {
        gSens.rxDrops++;
    }
    IOSimpleLockUnlock(gSens.rxLock);
    signalSensors();
}

int qrtrEmit(uint32_t type, uint32_t fromPort, uint32_t dstNode, uint32_t dstPort, const uint8_t *data, uint32_t len)
{
    static uint8_t pkt[kQrtrMaxPkt];
    const uint32_t padded = (len + 3u) & ~3u;
    if (kQrtrHeader + padded > sizeof(pkt) || !opd2404_adsp_qrtr_send) {
        gSens.qrtrTxFail++;
        return -1;
    }
    put32(pkt + 0, 1u);
    put32(pkt + 4, type);
    put32(pkt + 8, kLocalNode);
    put32(pkt + 12, fromPort);
    put32(pkt + 16, 0u);
    put32(pkt + 20, len);
    put32(pkt + 24, dstNode);
    put32(pkt + 28, dstPort);
    if (len) memcpy(pkt + kQrtrHeader, data, len);
    if (padded > len) memset(pkt + kQrtrHeader + len, 0, padded - len);
    int sendRc = -1;
    for (unsigned attempt = 0; attempt < 80; ++attempt) {
        sendRc = opd2404_adsp_qrtr_send(pkt, kQrtrHeader + padded);
        if (sendRc == 0 || sendRc != -1) break; // only retry QcomGlinkAgain (-1)
        IOSleep(5);
    }
    if (sendRc != 0) {
        gSens.qrtrTxFail++;
        return -1;
    }
    gSens.qrtrTx++;
    return 0;
}

int qrtrCtrl(uint32_t cmd, const uint32_t w[4])
{
    uint8_t buf[20]{};
    put32(buf, cmd);
    for (unsigned i = 0; w && i < 4; ++i) put32(buf + 4 + 4 * i, w[i]);
    return qrtrEmit(cmd, kQrtrPortCtrl, gSens.remoteNode, kQrtrPortCtrl, buf, sizeof(buf));
}

void qrtrAnnounceLocal()
{
    const uint32_t wLoc[4] = { kServlocService, kServlocInstance, kLocalNode, kLocatorPort };
    qrtrCtrl(kQrtrNewServer, wLoc);
}

// ---- QMI helpers & Service Locator (0x40:0x101) ----
struct QmiMsg {
    uint8_t type;
    uint16_t txn;
    uint16_t msgId;
    uint16_t len;
    const uint8_t *tlvs;
};

bool qmiParse(const uint8_t *data, uint32_t len, QmiMsg &m)
{
    if (len < 7u) return false;
    m.type = data[0];
    m.txn = le16(data + 1);
    m.msgId = le16(data + 3);
    m.len = le16(data + 5);
    if (m.len > len - 7u) return false;
    m.tlvs = data + 7u;
    return true;
}

const uint8_t *qmiTlv(const QmiMsg &m, uint8_t tag, uint32_t &sz)
{
    for (uint32_t at = 0; at + 3u <= m.len;) {
        const uint32_t n = le16(m.tlvs + at + 1u);
        if (n > m.len - at - 3u) return nullptr;
        if (m.tlvs[at] == tag) { sz = n; return m.tlvs + at + 3u; }
        at += 3u + n;
    }
    return nullptr;
}

struct PdDomain {
    const char *domain;
    uint32_t instance;
    const char *service;
};

const PdDomain kDomains[] = {
    { "msm/adsp/audio_pd",   74u, "avs/audio" },
    { "msm/adsp/root_pd",    74u, nullptr },
    { "msm/adsp/charger_pd", 74u, nullptr },
    { "msm/adsp/sensor_pd",  74u, nullptr },
    { "msm/cdsp/root_pd",    76u, nullptr },
    { "msm/modem/root_pd",  180u, "gps/gps_service" },
};

bool strEqBytes(const char *s, const uint8_t *b, uint32_t n)
{
    uint32_t i = 0;
    for (; i < n && s[i]; ++i) if (static_cast<uint8_t>(s[i]) != b[i]) return false;
    return i == n && !s[i];
}

void handleLocator(uint32_t srcNode, uint32_t srcPort, const uint8_t *data, uint32_t len)
{
    gSens.locReqs++;
    QmiMsg m{};
    if (!qmiParse(data, len, m) || m.type != 0u || m.msgId != kServlocGetDomainList) return;
    uint32_t nameLen = 0, offLen = 0;
    const uint8_t *name = qmiTlv(m, 0x01u, nameLen);
    const uint8_t *skip = qmiTlv(m, 0x10u, offLen);
    if (!name || nameLen > 64u || (skip && offLen != 4u)) return;
    while (nameLen && !name[nameLen - 1]) --nameLen;
    const uint32_t first = skip ? le32(skip) : 0u;

    uint8_t out[512]{};
    uint8_t *p = out + 7u;
    p[0] = 0x02u; put16(p + 1, 4u); put32(p + 3, 0u); p += 7u;
    uint32_t total = 0, listed = 0;
    uint8_t *list = p + 10u;
    uint8_t *entry = list + 4u;
    for (const auto &d : kDomains) {
        const bool match = strEqBytes("tms/servreg", name, nameLen) ||
                           (d.service && strEqBytes(d.service, name, nameLen));
        if (!match) continue;
        const uint32_t idx = total++;
        if (idx < first || listed >= 16u) continue;
        const uint32_t dn = static_cast<uint32_t>(strlen(d.domain));
        if (static_cast<size_t>(entry - out) + 1u + dn + 9u > sizeof(out)) break;
        entry[0] = static_cast<uint8_t>(dn);
        memcpy(entry + 1u, d.domain, dn);
        entry += 1u + dn;
        put32(entry, d.instance);
        entry[4] = 0u;
        put32(entry + 5, 0u);
        entry += 9u;
        listed++;
    }
    p[0] = 0x10u; put16(p + 1, 2u); put16(p + 3, total); p += 5u;
    p[0] = 0x11u; put16(p + 1, 2u); put16(p + 3, 1u); p += 5u;
    if (listed) {
        p[0] = 0x12u; put16(p + 1, static_cast<uint32_t>(entry - p - 3u)); p[3] = static_cast<uint8_t>(listed);
        p = entry;
    }
    out[0] = 2u; // QMI_RESPONSE
    put16(out + 1, m.txn);
    put16(out + 3, m.msgId);
    put16(out + 5, static_cast<uint32_t>(p - out - 7u));
    if (qrtrEmit(kQrtrData, kLocatorPort, srcNode, srcPort, out, static_cast<uint32_t>(p - out)) == 0)
        gSens.locAns++;
}

// ---- Minimal Protobuf encoder/decoder for Qualcomm SEE (SNS_CLIENT_SVC = 0x190) ----
struct PbWriter {
    uint8_t *buf;
    uint32_t pos, cap;
    bool err;
    void putByte(uint8_t v) { if (pos < cap) buf[pos++] = v; else err = true; }
    void putVarint(uint64_t v) {
        do {
            uint8_t b = static_cast<uint8_t>(v & 0x7fu);
            v >>= 7;
            if (v) b |= 0x80u;
            putByte(b);
        } while (v);
    }
    void putFixed32(uint32_t v) {
        for (int i = 0; i < 4; ++i) putByte(static_cast<uint8_t>(v >> (8 * i)));
    }
    void putFixed64(uint64_t v) {
        for (int i = 0; i < 8; ++i) putByte(static_cast<uint8_t>(v >> (8 * i)));
    }
    void putBytes(uint32_t field, const void *data, uint32_t len) {
        putVarint((static_cast<uint64_t>(field) << 3) | 2u);
        putVarint(len);
        if (pos + len <= cap) {
            if (len) memcpy(buf + pos, data, len);
            pos += len;
        } else {
            err = true;
        }
    }
};

struct PbReader {
    const uint8_t *buf;
    uint32_t pos, len;
    bool readVarint(uint64_t &out) {
        out = 0;
        for (unsigned shift = 0; shift < 64u && pos < len; shift += 7u) {
            const uint8_t b = buf[pos++];
            out |= static_cast<uint64_t>(b & 0x7fu) << shift;
            if (!(b & 0x80u)) return true;
        }
        return false;
    }
    bool readFixed32(uint32_t &out) {
        if (pos + 4u > len) return false;
        out = le32(buf + pos);
        pos += 4u;
        return true;
    }
    bool readFixed64(uint64_t &out) {
        if (pos + 8u > len) return false;
        out = le64(buf + pos);
        pos += 8u;
        return true;
    }
    bool skip(uint32_t wire) {
        uint64_t v = 0;
        switch (wire) {
        case 0u: return readVarint(v);
        case 1u: if (pos + 8u > len) return false; pos += 8u; return true;
        case 2u: if (!readVarint(v) || v > len - pos) return false; pos += static_cast<uint32_t>(v); return true;
        case 5u: if (pos + 4u > len) return false; pos += 4u; return true;
        default: return false;
        }
    }
};

bool sendSscRequestEx(uint64_t suidLo, uint64_t suidHi, uint32_t msgId, const uint8_t *inner, uint32_t innerLen, uint32_t batchPeriodUs, uint32_t deliveryType)
{
    if (!gSens.sscFound) return false;
    uint8_t suidBuf[24];
    PbWriter ws{suidBuf, 0, sizeof(suidBuf), false};
    ws.putVarint((1u << 3) | 1u); ws.putFixed64(suidLo);
    ws.putVarint((2u << 3) | 1u); ws.putFixed64(suidHi);

    uint8_t suspBuf[16];
    PbWriter wsu{suspBuf, 0, sizeof(suspBuf), false};
    wsu.putVarint((1u << 3) | 0u); wsu.putVarint(1u); // SNS_STD_CLIENT_PROCESSOR_APSS = 1
    wsu.putVarint((2u << 3) | 0u); wsu.putVarint(deliveryType); // 0=WAKEUP, 1=NO_WAKEUP

    uint8_t reqBuf[128];
    PbWriter wr{reqBuf, 0, sizeof(reqBuf), false};
    if (batchPeriodUs) {
        uint8_t batchBuf[16];
        PbWriter wb{batchBuf, 0, sizeof(batchBuf), false};
        wb.putVarint((1u << 3) | 0u); wb.putVarint(batchPeriodUs);
        wr.putBytes(1u, batchBuf, wb.pos);
    }
    if (inner && innerLen) wr.putBytes(2u, inner, innerLen);

    uint8_t pb[256];
    PbWriter w{pb, 0, sizeof(pb), false};
    w.putBytes(1u, suidBuf, ws.pos);
    if (gSens.useVarintMsgId) {
        w.putVarint((2u << 3) | 0u); w.putVarint(msgId);
    } else {
        w.putVarint((2u << 3) | 5u); w.putFixed32(msgId);
    }
    w.putBytes(3u, suspBuf, wsu.pos);
    w.putBytes(4u, reqBuf, wr.pos);
    if (ws.err || wsu.err || wr.err || w.err) return false;

    // Wrap in QMI SSC Control (0x0020): TLV 0x01 = uint16 len + protobuf bytes
    uint8_t qmi[320]{};
    const uint16_t tlvLen = static_cast<uint16_t>(2u + w.pos);
    qmi[0] = 0u; // QMI_REQUEST
    put16(qmi + 1, gSens.qmiTxn++);
    put16(qmi + 3, kSscMsgReq);
    put16(qmi + 5, static_cast<uint16_t>(3u + tlvLen));
    qmi[7] = 0x01u;
    put16(qmi + 8, tlvLen);
    put16(qmi + 10, static_cast<uint16_t>(w.pos));
    memcpy(qmi + 12, pb, w.pos);
    const uint32_t totalLen = 12u + w.pos;
    if (qrtrEmit(kQrtrData, kSscClientPort, gSens.sscNode, gSens.sscPort, qmi, totalLen) == 0) {
        gSens.sscReqs++;
        return true;
    }
    return false;
}

bool sendSscRequest(uint64_t suidLo, uint64_t suidHi, uint32_t msgId, const uint8_t *inner, uint32_t innerLen, uint32_t batchPeriodUs)
{
    return sendSscRequestEx(suidLo, suidHi, msgId, inner, innerLen, batchPeriodUs, 0u);
}

void queryAllSuids()
{
    auto sendQuery = [](const char *name, bool regUpdates, bool defOnly) {
        uint8_t inner[64];
        PbWriter wi{inner, 0, sizeof(inner), false};
        wi.putBytes(1u, name, static_cast<uint32_t>(strlen(name)));
        wi.putVarint((2u << 3) | 0u); wi.putVarint(regUpdates ? 1u : 0u);
        wi.putVarint((3u << 3) | 0u); wi.putVarint(defOnly ? 1u : 0u);
        (void)sendSscRequest(kSuidLookupLo, kSuidLookupHi, kSnsSuidReqMsgId, inner, wi.pos, 0u);
    };
    for (unsigned i = 0; i < kSensCount; ++i) {
        sendQuery(kSensorNames[i], true, false);
    }
    sendQuery("registry", true, false);
    sendQuery("", false, false);
    gSens.suidQueried = true;
    gSens.suidQueryMs = nowMs();
}

bool requestStream(unsigned idx, bool batch)
{
    auto &s = gSens.sens[idx];
    if (idx == kSensMagCal) {
        return sendSscRequestEx(s.suidLo, s.suidHi, kSnsStdOnChangeCfgMsgId, nullptr, 0u,
                                batch ? 10000000u : 0u, batch ? 1u : 0u);
    }
    // Screen-on: 2 Hz ALS, 50 Hz Accel/Gyro/GameRv/Rotv, 20 Hz Mag.
    // Screen-off quiet batch: 1.0 Hz (0x3f800000) + SNS_CLIENT_DELIVERY_NO_WAKEUP (1) + 10s batch
    // so ADSP stops waking APSS and cuts MEMS Gyro/IMU power by >95% while keeping SUID live!
    const uint32_t activeRateBits = (idx == kSensAls) ? 0x40000000u :
        ((idx == kSensAccel || idx == kSensGyro || idx == kSensGameRv || idx == kSensRotv) ? 0x42480000u :
         (idx == kSensMag ? 0x41a00000u : 0x40a00000u));
    const uint32_t rateBits = batch ? 0x3f800000u : activeRateBits;
    uint8_t inner[16];
    PbWriter wi{inner, 0, sizeof(inner), false};
    wi.putVarint((1u << 3) | 5u);
    wi.putFixed32(rateBits);
    const uint32_t us = (idx == kSensAccel || idx == kSensGyro || idx == kSensGameRv || idx == kSensRotv) ? 20000u :
                        (idx == kSensMag ? 50000u : 200000u);
    return sendSscRequestEx(s.suidLo, s.suidHi, kSnsStdSensorCfgMsgId, inner, wi.pos,
                            batch ? 10000000u : us, batch ? 1u : 0u);
}

void subscribeSensor(unsigned idx, bool forceStream)
{
    auto &s = gSens.sens[idx];
    if (!s.hasSuid) return;
    bool sent=false;
    const bool onChange = (!forceStream) && (idx == kSensAls || idx == kSensHall || idx == kSensMagCal);
    if (onChange) {
        sent=sendSscRequest(s.suidLo, s.suidHi, kSnsStdOnChangeCfgMsgId, nullptr, 0u, 0u);
    } else {
        sent=requestStream(idx,false);
    }
    s.subSent=sent;
    if(sent){s.failures=0;s.retryMs=0;}
    else {
        ++s.failures;
        s.retryMs=nowMs()+500;
        IOLog("cai-sns: slot=%u failures=%u\n",idx,s.failures);
    }
}

// Owned exclusively by sensorsThread. Check every decoded event, including
// transients inside one SEE batch, against a fixed reference (not a rolling delta).
struct MotionIdle {
    uint64_t since;
    int32_t reference[3];
    bool asleep;
    void observe(unsigned idx, const int32_t *v, uint64_t now) {
        if (!asleep) return;
        if (idx == kSensGyro) {
            for (unsigned i=0;i<3;++i)
                if (v[i] < -35 || v[i] > 35) since=0;
        } else if (idx == kSensAccel) {
            for (unsigned i=0;i<3;++i) {
                const int64_t d=int64_t(v[i])-reference[i];
                if (d < -180 || d > 180) since=0;
            }
            if (!since) {
                for (unsigned i=0;i<3;++i) reference[i]=v[i];
                since=now;
            }
        }
    }
};
MotionIdle motionIdle;

static bool motionStale(const SensorSlot &s, uint64_t now, bool dark)
{
    const bool batched=dark && s.batch.batched && !s.batch.disabled;
    return now-s.lastMs >= (batched ? 10000u+2000u : 500u);
}

void batchFailed(MotionBatch &b, uint64_t now)
{
    // Delivery may have changed even if the response was lost. Reassert the
    // low-latency configuration, then keep it until a fresh service attach.
    b.disabled=true;
    b.pending=false;
    b.batched=true;
    b.deadline=b.restoreTries ? now+500 : now;
}

void batchResponse(uint16_t txn, bool ok)
{
    for (unsigned i=0;i<kSensCount;++i) {
        if (i == kSensHall) continue;
        auto &b=gSens.sens[i].batch;
        if (!b.pending || b.txn!=txn) continue;
        const uint64_t now=nowMs();
        if (ok && now<b.deadline) {
            b.pending=false;
            b.restoreTries=0;
            b.deadline=0;
        } else {
            // Log a late success only on the transition to disabled.
            const bool report=!ok || (!b.disabled && unixnu_fix_log_enabled());
            batchFailed(b,now);
            if (report) UNIXNU_FIX_FALLBACK("Stage-1", "Power", "PadSensors:batchResponse",
                "slot=%u txn=%u reason=%s", i, unsigned(txn), ok ? "QMI_RESP_TIMEOUT" : "QMI_RESP_ERR");
        }
        break;
    }
}

void updateMotionBatch(bool asleep, uint64_t now, uint64_t &next)
{
    const bool resumed=motionIdle.asleep && !asleep;
    if (!asleep || !gSens.sscFound) motionIdle.since=0;
    motionIdle.asleep=asleep;
    if (!gSens.sscFound) return;
    const auto &a=gSens.sens[kSensAccel];
    const auto &g=gSens.sens[kSensGyro];
    const bool fresh=a.events && g.events && a.dataCount>=3 && g.dataCount>=3 &&
                     !motionStale(a,now,asleep) && !motionStale(g,now,asleep);
    if (!fresh) motionIdle.since=0;
    const bool quiet = asleep && motionIdle.since && now >= motionIdle.since + 2000;
    static bool sLastStandbyNoWake = false;
    if (quiet != sLastStandbyNoWake) {
        sLastStandbyNoWake = quiet;
        UNIXNU_FIX_LOG("Stage-1", "Power", "SEE standby delivery_no_wakeup=%u asleep=%u", unsigned(quiet), unsigned(asleep));
    }
    for (unsigned i = 0; i < kSensCount; ++i) {
        if (i == kSensHall) continue;
        auto &s=gSens.sens[i];
        if (!s.hasSuid || !s.subSent || !s.events) continue;
        auto &b=s.batch;
        if (b.pending && now>=b.deadline) batchFailed(b,now);
        // Bound retries per wake. A new resume must still be able to repair
        // delivery after a transient outage exhausted the previous attempts.
        if (resumed && b.batched && !b.pending) b.restoreTries=0;
        // On the first wake pass the preceding gap belongs to the dark
        // stream. quiet is already false, so restore low latency immediately.
        const bool stale=motionStale(s,now,asleep || resumed);
        if (stale && b.batched) b.disabled=true;
        const bool want=quiet && !b.disabled && !stale;
        // Waking or moving supersedes even an unacknowledged batch request.
        if (want!=b.batched && (!b.pending || !want) &&
            (!b.restoreTries || now>=b.deadline) && b.restoreTries<3) {
            b.txn=gSens.qmiTxn;
            if (!want) ++b.restoreTries;
            if (requestStream(i,want)) {
                b.batched=want;
                b.pending=true;
                b.deadline=now+750;
            } else if (want) {
                b.disabled=true;
            } else batchFailed(b,now);
        }
        if ((b.pending || (b.restoreTries && b.restoreTries<3)) && b.deadline<next)
            next=b.deadline;
        if (b.batched && !asleep && !motionStale(s,now,false) && s.lastMs+500<next) next=s.lastMs+500;
    }
}

// The SEE worker is the only writer. This source is on-change. A reading
// received while dark can be the only indication of the new environment.
struct OpdLightDelivery {
    int32_t latest, pushed;
    uint64_t pushedAt, nextTry;
    bool pending;
    int32_t read() const { return __atomic_load_n(&latest,__ATOMIC_ACQUIRE); }
    void reset() {
        __atomic_store_n(&latest,-1,__ATOMIC_RELEASE);
        pushed=-1;
        pushedAt=nextTry=0;
        pending=false;
    }
    void deliver(uint64_t now) {
        if (!pending || now<nextTry || !opd2404_als_hid_update || opd2404_gop_asleep()) return;
        const int32_t cur=read();
        if (cur<0) return;
        uint32_t started=1, before=0, after=0;
        nextTry=now+2000;
        if (opd2404_als_hid_stats) {
            opd2404_als_hid_stats(&started,&before,nullptr,nullptr,nullptr,nullptr);
            if (!started) return;
        }
        opd2404_als_hid_update(cur);
        if (opd2404_als_hid_stats) {
            opd2404_als_hid_stats(&started,&after,nullptr,nullptr,nullptr,nullptr);
            if (!started || before==after) return;
        }
        pending=false;
        pushed=cur;
        pushedAt=now;
    }
    void sample(int32_t cur,uint64_t now) {
        __atomic_store_n(&latest,cur,__ATOMIC_RELEASE);
        if (opd2404_gop_asleep()) {
            pending=true;
            nextTry=0;
            return;
        }
        const int64_t delta=int64_t(cur)-pushed;
        const int32_t step=pushed>25000 ? pushed/50 : 500;
        if (!pending && (pushed<0 || delta>=step || delta<=-step || now<pushedAt || now-pushedAt>=1000)) {
            pending=true;
            nextTry=0;
        }
        deliver(now);
    }
};
static OpdLightDelivery opdLight={-1,-1,0,0,false};

bool decodeSuidMsg(const uint8_t *buf, uint32_t len, uint64_t &lo, uint64_t &hi)
{
    PbReader r{buf, 0, len};
    bool gotLo = false, gotHi = false;
    while (r.pos < r.len) {
        uint64_t tag = 0;
        if (!r.readVarint(tag)) return false;
        const uint32_t field = static_cast<uint32_t>(tag >> 3);
        const uint32_t wire = static_cast<uint32_t>(tag & 7u);
        if (field == 1u && wire == 1u) { if (!r.readFixed64(lo)) return false; gotLo = true; }
        else if (field == 1u && wire == 0u) { if (!r.readVarint(lo)) return false; gotLo = true; }
        else if (field == 2u && wire == 1u) { if (!r.readFixed64(hi)) return false; gotHi = true; }
        else if (field == 2u && wire == 0u) { if (!r.readVarint(hi)) return false; gotHi = true; }
        else if (!r.skip(wire)) return false;
    }
    return gotLo && gotHi;
}

void decodeSuidEvent(const uint8_t *buf, uint32_t len)
{
    PbReader r{buf, 0, len};
    const uint8_t *dt = nullptr;
    uint32_t dtLen = 0;
    uint64_t lo = 0, hi = 0;
    bool hasSuid = false;
    uint32_t suidCount = 0;
    while (r.pos < r.len) {
        uint64_t tag = 0;
        if (!r.readVarint(tag)) return;
        const uint32_t field = static_cast<uint32_t>(tag >> 3);
        const uint32_t wire = static_cast<uint32_t>(tag & 7u);
        if (field == 1u && wire == 2u) {
            uint64_t slen = 0;
            if (!r.readVarint(slen) || slen > r.len - r.pos) return;
            dt = r.buf + r.pos;
            dtLen = static_cast<uint32_t>(slen);
            r.pos += dtLen;
        } else if (field == 2u && wire == 2u) {
            uint64_t mlen = 0;
            if (!r.readVarint(mlen) || mlen > r.len - r.pos) return;
            uint64_t tlo = 0, thi = 0;
            if (decodeSuidMsg(r.buf + r.pos, static_cast<uint32_t>(mlen), tlo, thi)) {
                suidCount++;
                if (!hasSuid) { lo = tlo; hi = thi; hasSuid = true; }
            }
            r.pos += static_cast<uint32_t>(mlen);
        } else {
            if (!r.skip(wire)) return;
        }
    }
    if (!dt || !dtLen) {
        if (suidCount) gSens.allSuidCount = suidCount;
        return;
    }
    if (!hasSuid) return;
    while (dtLen && dt[dtLen - 1] == 0) --dtLen;
    if (strEqBytes("registry", dt, dtLen)) {
        gSens.regSuidFound = suidCount;
        return;
    }
    for (unsigned i = 0; i < kSensCount; ++i) {
        if (strEqBytes(kSensorNames[i], dt, dtLen)) {
            auto &slot=gSens.sens[i];
            if(!slot.hasSuid || slot.suidLo!=lo || slot.suidHi!=hi){
                if (slot.hasSuid) {
                    if (i==kSensAls) opdLight.reset();
                    else if (i!=kSensHall) __atomic_add_fetch(&poseEpoch,1u,__ATOMIC_RELEASE);
                    slot.lastMs=0;
                    slot.dataCount=0;
                    slot.status=0;
                    for (unsigned j=0;j<5;++j) { slot.valMilli[j]=0; slot.valBits[j]=0; }
                }
                slot.batch={};
                slot.events=0;
                if(i==kSensAccel || i==kSensGyro) motionIdle.since=0;
                slot.subSent=false;
                slot.subFallback=false;
                slot.failures=0;
                slot.retryMs=0;
            }
            gSens.sens[i].suidLo = lo;
            gSens.sens[i].suidHi = hi;
            gSens.sens[i].hasSuid = true;
            if (!slot.subSent && !slot.failures) {
                subscribeSensor(i, false);
                UNIXNU_FIX_LOG("Stage-1", "Sensors", "SEE SUID attached slot=%u (%s) sub=%u",
                    i, kSensorNames[i], unsigned(slot.subSent));
            }
            break;
        }
    }
}

// A client indication can carry several samples for one SUID. Inspect every
// sample for movement, then publish just its newest vector to the HID mailbox.
struct MotionDelivery {
    unsigned idx=0;
    uint32_t seq=0;
    int32_t xyz[3]={};
    uint32_t epoch=0;
    // onQrtrState can signal a reconnect before sensorsThread gets back
    // to the top of its loop and resets the sensor subscriptions.
    const uint32_t up=__atomic_load_n(&gSens.linkUpEvent,__ATOMIC_ACQUIRE);
    const uint32_t down=__atomic_load_n(&gSens.linkDownEvent,__ATOMIC_ACQUIRE);
    bool current(uint32_t captured) const {
        return captured==__atomic_load_n(&poseEpoch,__ATOMIC_ACQUIRE) &&
               up==__atomic_load_n(&gSens.linkUpEvent,__ATOMIC_ACQUIRE) &&
               down==__atomic_load_n(&gSens.linkDownEvent,__ATOMIC_ACQUIRE);
    }
    void publish() const {
        if(idx && opd2404_gop_asleep() && current(epoch))
            cai_motion_sample_at(idx-kSensAccel,xyz,seq,epoch);
    }
};

// The observed cold SEE sample saturated all three signed HID axes at
// status 0. Do not suppress valid high-rate, single-axis motion.
static bool r3GyroClipped(const int32_t *v,uint32_t status) {
    if(status) return false;
    for(unsigned i=0;i<3;++i) if(v[i]>=-32768 && v[i]<=32767)return false;
    return true;
}
void decodeStdSensorEvent(unsigned idx, const uint8_t *buf, uint32_t len, MotionDelivery &delivery)
{
    const uint32_t sampleEpoch=__atomic_load_n(&poseEpoch,__ATOMIC_ACQUIRE);
    auto &s = gSens.sens[idx];
    PbReader r{buf, 0, len};
    uint32_t cnt = 0;
    // Keep partial frames out of the shared sensor slot. A gyro status
    // omitted on the wire cannot inherit a previous high accuracy value.
    uint32_t bitsBuf[5]={};
    int32_t milliBuf[5]={};
    uint32_t quality=0; // an omitted status is not a calibration result
    while (r.pos < r.len) {
        uint64_t tag = 0;
        if (!r.readVarint(tag)) return;
        const uint32_t field = static_cast<uint32_t>(tag >> 3);
        const uint32_t wire = static_cast<uint32_t>(tag & 7u);
        if (field == 1u && wire == 5u) {
            uint32_t bits = 0;
            if (!r.readFixed32(bits)) return;
            if (cnt < 5u) { bitsBuf[cnt] = bits; milliBuf[cnt] = ieee754ToMilli(bits); }
            cnt++;
        } else if (field == 1u && wire == 2u) {
            // Packed repeated float
            uint64_t plen = 0;
            if (!r.readVarint(plen) || plen > r.len - r.pos) return;
            if (plen & 3u) return;
            const uint32_t end = r.pos + static_cast<uint32_t>(plen);
            while (r.pos + 4u <= end) {
                uint32_t bits = 0;
                r.readFixed32(bits);
                if (cnt < 5u) { bitsBuf[cnt] = bits; milliBuf[cnt] = ieee754ToMilli(bits); }
                cnt++;
            }
            r.pos = end;
        } else if (field == 2u && wire == 0u) {
            uint64_t st = 0;
            if (!r.readVarint(st)) return;
            if(st>3u) return;
            quality = static_cast<uint32_t>(st);
        } else {
            if (!r.skip(wire)) return;
        }
    }
    if(idx==kSensGyro) {
        bool valid=cnt>=3;
        for(unsigned i=0;i<3 && valid;i++)
            valid=(bitsBuf[i]&0x7f800000u)!=0x7f800000u;
        const bool clipped=valid && r3GyroClipped(milliBuf,quality);
        static unsigned dropped,accepted;
        if(!valid || clipped) {
            if(++dropped<=2 || dropped==50 || dropped==500)
                UNIXNU_FIX_FALLBACK("Stage-R3","Gyro","discard",
                    "n=%u status=%u clip3=%u raw=%08x,%08x,%08x mrad_s=%d,%d,%d drops=%u",
                    cnt,quality,unsigned(clipped),bitsBuf[0],bitsBuf[1],bitsBuf[2],
                    milliBuf[0],milliBuf[1],milliBuf[2],dropped);
            return;
        }
        if(++accepted==50 || accepted==500)
            UNIXNU_FIX_LOG("Stage-R3","Gyro","accepted=%u drops=%u status=%u raw=%08x,%08x,%08x mrad_s=%d,%d,%d",
                accepted,dropped,quality,bitsBuf[0],bitsBuf[1],bitsBuf[2],
                milliBuf[0],milliBuf[1],milliBuf[2]);
    } else {
        const bool quat=idx==kSensGameRv || idx==kSensRotv;
        const bool vector=idx==kSensMag || idx==kSensAccel || idx==kSensMagCal;
        if(!cnt || (vector && cnt<3) || (quat && cnt<4))return;
        uint32_t norm2=0;
        for(unsigned i=0;i<cnt && i<5;++i){
            if((bitsBuf[i]&0x7f800000u)==0x7f800000u)return;
            // Bound Q15 normalization and sum of squared cross-products.
            if(vector && i<3 && (milliBuf[i]<-134217728 || milliBuf[i]>134217728))return;
            if(quat && i<4){
                const int32_t v=milliBuf[i];
                if(v<-1001 || v>1001)return;
                norm2+=uint32_t(v*v); // at most 4 * 1001^2 total
            }
        }
        // Rounding four axes to milli-units changes a unit vector's squared
        // norm by at most 2001. Allow an extra ~0.1% in sensor magnitude.
        if(quat && (norm2<995904u || norm2>1004096u))return;
        if(idx==kSensAls && (milliBuf[0]<0 || milliBuf[0]>=2000000000))return;
    }
    s.status=quality;
    for(unsigned i=0;i<cnt && i<5u;++i){
        s.valBits[i]=bitsBuf[i];
        s.valMilli[i]=milliBuf[i];
    }
    if (cnt) {
        s.dataCount = cnt;
        s.events++;
        const uint64_t now=nowMs();
        if ((idx==kSensAccel || idx==kSensGyro) && motionStale(s,now,motionIdle.asleep)) {
            motionIdle.since=0;
            // RX drains before the worker checks deadlines. A late packet
            // cannot erase an actual dark timeout by replacing lastMs.
            if (motionIdle.asleep && s.batch.batched) s.batch.disabled=true;
        }
        s.lastMs=now;
        if(cnt>=3 && (idx==kSensAccel || idx==kSensGyro || idx==kSensMag)){

            // Each new vector supersedes a deferred one, even if the
            // display woke between events in the same indication.
            delivery.idx=0;
            if(!delivery.current(sampleEpoch))return;
            motionIdle.observe(idx,s.valMilli,s.lastMs);
            if (s.batch.batched && motionIdle.asleep && opd2404_gop_asleep()) {
                delivery.idx=idx;
                delivery.epoch=sampleEpoch;
                delivery.seq=s.events;
                for (unsigned i=0;i<3;++i) delivery.xyz[i]=s.valMilli[i];
            } else {
                cai_motion_sample_at(idx-kSensAccel,s.valMilli,s.events,sampleEpoch);
                if(delivery.current(sampleEpoch)) cai_fusion_sample_at(idx,s.valMilli,s.valBits,cnt,s.status,sampleEpoch);
            }
        } else if (!opd2404_gop_asleep() && (idx == kSensMagCal || idx == kSensGameRv || idx == kSensRotv)) {
            if(delivery.current(sampleEpoch)) cai_fusion_sample_at(idx,s.valMilli,s.valBits,cnt,s.status,sampleEpoch);
        }
        if (idx == kSensAls) {
            static unsigned alsSamples=0;
            if (alsSamples<3u && !opd2404_gop_asleep()) {
                ++alsSamples;
                UNIXNU_FIX_LOG("Stage-2","TrueTone",
                    "ALS fields=%u status=%u mlux=%d raw1_milli=%d raw2_milli=%d raw3_milli=%d raw4_milli=%d HID=lux CCT=unverified",
                    cnt,s.status,s.valMilli[0],cnt>1 ? s.valMilli[1] : 0,cnt>2 ? s.valMilli[2] : 0,
                    cnt>3 ? s.valMilli[3] : 0,cnt>4 ? s.valMilli[4] : 0);
            }
            opdLight.sample(s.valMilli[0],s.lastMs);
        }
    }
}

void decodeClientEvent(const uint8_t *pb, uint32_t len)
{
    // Pass 1: find SUID (field 1) regardless of field ordering in the protobuf wire stream
    uint64_t suidLo = 0, suidHi = 0;
    bool hasSuid = false;
    {
        PbReader r1{pb, 0, len};
        while (r1.pos < r1.len) {
            uint64_t tag = 0;
            if (!r1.readVarint(tag)) break;
            const uint32_t field = static_cast<uint32_t>(tag >> 3);
            const uint32_t wire = static_cast<uint32_t>(tag & 7u);
            if (field == 1u && wire == 2u) {
                uint64_t slen = 0;
                if (!r1.readVarint(slen) || slen > r1.len - r1.pos) break;
                hasSuid = decodeSuidMsg(r1.buf + r1.pos, static_cast<uint32_t>(slen), suidLo, suidHi);
                r1.pos += static_cast<uint32_t>(slen);
            } else {
                if (!r1.skip(wire)) break;
            }
        }
    }
    if (hasSuid) gSens.lastIndSuidLo = suidLo;

    // Pass 2: decode all events (field 2)
    MotionDelivery delivery{};
    PbReader r{pb, 0, len};
    while (r.pos < r.len) {
        uint64_t tag = 0;
        if (!r.readVarint(tag)) return;
        const uint32_t field = static_cast<uint32_t>(tag >> 3);
        const uint32_t wire = static_cast<uint32_t>(tag & 7u);
        if (field == 2u && wire == 2u) {
            uint64_t elen = 0;
            if (!r.readVarint(elen) || elen > r.len - r.pos) return;
            PbReader er{r.buf + r.pos, 0, static_cast<uint32_t>(elen)};
            uint32_t msgId = 0;
            const uint8_t *payload = nullptr;
            uint32_t payLen = 0;
            while (er.pos < er.len) {
                uint64_t etag = 0;
                if (!er.readVarint(etag)) break;
                const uint32_t ef = static_cast<uint32_t>(etag >> 3);
                const uint32_t ew = static_cast<uint32_t>(etag & 7u);
                if (ef == 1u && ew == 5u) { if (!er.readFixed32(msgId)) break; }
                else if (ef == 1u && ew == 0u) { uint64_t v = 0; if (!er.readVarint(v)) break; msgId = static_cast<uint32_t>(v); }
                else if (ef == 3u && ew == 2u) {
                    uint64_t pl = 0;
                    if (!er.readVarint(pl) || pl > er.len - er.pos) break;
                    payload = er.buf + er.pos;
                    payLen = static_cast<uint32_t>(pl);
                    er.pos += payLen;
                } else {
                    if (!er.skip(ew)) break;
                }
            }
            if (msgId) gSens.lastIndEvtMsgId = msgId;
            if (hasSuid && payload && payLen) {
                if (suidLo == kSuidLookupLo && suidHi == kSuidLookupHi &&
                    (msgId == kSnsSuidEventMsgId || msgId == 1024u)) {
                    decodeSuidEvent(payload, payLen);
                } else if (msgId == kSnsStdSensorEventMsgId) {
                    for (unsigned i = 0; i < kSensCount; ++i) {
                        if (gSens.sens[i].hasSuid && gSens.sens[i].suidLo == suidLo && gSens.sens[i].suidHi == suidHi) {
                            decodeStdSensorEvent(i,payload,payLen,delivery);
                            break;
                        }
                    }
                }
            }
            r.pos += static_cast<uint32_t>(elen);
        } else {
            if (!r.skip(wire)) return;
        }
    }
    delivery.publish();
}

void handleSscMessage(const uint8_t *data, uint32_t len)
{
    QmiMsg m{};
    if (!qmiParse(data, len, m)) return;
    if (m.type == 2u && m.msgId == kSscMsgReq) {
        gSens.sscResps++;
        uint32_t sz = 0;
        if (const uint8_t *cid = qmiTlv(m, 0x10u, sz); cid && sz == 8u) gSens.sscClientId = le64(cid);
        // Accept an explicit success only. A failure in either the QMI
        // operation or the embedded SEE result takes precedence.
        uint32_t opSize=0, resSize=0;
        const auto *op=qmiTlv(m,0x02u,opSize);
        const auto *res=qmiTlv(m,0x11u,resSize);
        const bool valid=(op || res) && (!op || opSize==4) && (!res || resSize==4);
        gSens.sscLastResp=valid ? (op && le32(op) ? le32(op) : (res ? le32(res) : 0u)) : ~0u;
        const bool ok=gSens.sscLastResp==0;
        if(!ok) ++gSens.sscRespErrs;
        batchResponse(m.txn,ok);
    } else if (m.type == 4u && (m.msgId == kSscIndSmall || m.msgId == kSscIndLarge)) {
        gSens.sscInds++;
        gSens.lastIndQmi = m.msgId;
        uint32_t sz = 0;
        if (const uint8_t *cid = qmiTlv(m, 0x01u, sz); cid && sz == 8u) gSens.sscClientId = le64(cid);
        if (const uint8_t *arr = qmiTlv(m, 0x02u, sz); arr && sz >= 2u) {
            gSens.lastIndTlvLen = sz;
            const uint32_t copyN = sz < sizeof(gSens.lastIndRaw) ? sz : static_cast<uint32_t>(sizeof(gSens.lastIndRaw));
            memcpy(gSens.lastIndRaw, arr, copyN);
            gSens.lastIndRawLen = copyN;
            if (sz >= 2u && le16(arr) == sz - 2u) {
                decodeClientEvent(arr + 2u, sz - 2u);
            } else if (sz >= 4u && le32(arr) == sz - 4u) {
                decodeClientEvent(arr + 4u, sz - 4u);
            } else {
                decodeClientEvent(arr, sz);
            }
        }
    }
}

void handleRemoteServer(const uint8_t *w, bool add)
{
    const uint32_t svc = le32(w), inst = le32(w + 4), node = le32(w + 8), port = le32(w + 12);
    if (!svc && !inst && !node && !port) return;
    for (uint32_t i = 0; i < gSens.remoteCount; ++i) {
        if (gSens.remote[i].node != node || gSens.remote[i].port != port) continue;
        if (add) {
            gSens.remote[i].service = svc;
            gSens.remote[i].instance = inst;
        } else {
            gSens.remote[i] = gSens.remote[--gSens.remoteCount];
        }
        goto checkSsc;
    }
    if (add && gSens.remoteCount < kMaxRemoteSvcs) {
        gSens.remote[gSens.remoteCount++] = { svc, inst, node, port };
    }
checkSsc:
    if (svc == kSscService) {
        if (add) {
            if(!gSens.sscFound || gSens.sscNode!=node || gSens.sscPort!=port){
                opdLight.reset();
                if (gSens.sscFound) __atomic_add_fetch(&poseEpoch,1u,__ATOMIC_RELEASE);
                gSens.suidQueried=false;
                gSens.triedAltMsgId=false;
                gSens.requeriedAfterRpc=false;
                motionIdle.since=0;
                for(auto &slot:gSens.sens){
                    slot.batch={};
                    slot.hasSuid=false;
                    slot.subSent=false;
                    slot.subFallback=false;
                    slot.failures=0;
                    slot.events=0;
                }
            }
            gSens.sscFound = true;
            gSens.sscNode = node;
            gSens.sscPort = port;
            { gSens.stage = 4; cai_step(2,4); }
        } else if (gSens.sscNode == node && gSens.sscPort == port) {
            opdLight.reset();
            if (gSens.sscFound) __atomic_add_fetch(&poseEpoch,1u,__ATOMIC_RELEASE);
            gSens.sscFound = false;
        }
    }
}

void processQrtrPacket(const uint8_t *pkt, uint32_t len)
{
    if (len < kQrtrHeader || le32(pkt) != 1u) { gSens.qrtrBad++; return; }
    const uint32_t type = le32(pkt + 4u);
    const uint32_t srcNode = le32(pkt + 8u);
    const uint32_t srcPort = le32(pkt + 12u);
    const uint32_t confirm = le32(pkt + 16u);
    const uint32_t size = le32(pkt + 20u);
    const uint32_t dstNode = le32(pkt + 24u);
    const uint32_t dstPort = le32(pkt + 28u);
    if (size > len - kQrtrHeader) { gSens.qrtrBad++; return; }
    const uint8_t *data = pkt + kQrtrHeader;
    gSens.qrtrRx++;
    if (type == kQrtrData) {
        gSens.qrtrData++;
        if (dstPort == kLocatorPort) handleLocator(srcNode, srcPort, data, size);
        else if (dstPort == kSscClientPort && gSens.sscFound &&
                 srcNode == gSens.sscNode && srcPort == gSens.sscPort) {
            // Ignore late samples from the prior server. The QRTR flow
            // confirmation below belongs to the transport in either case.
            handleSscMessage(data, size);
        }
        if (confirm) {
            // QRTR_TYPE_RESUME_TX carries the local client (dstNode, dstPort) whose RX flow window resumed.
            const uint32_t w[4] = { dstNode, dstPort, 0u, 0u };
            if (qrtrCtrl(kQrtrResumeTx, w) == 0) gSens.qrtrResumes++;
        }
        return;
    }
    if (size < 4u) { gSens.qrtrBad++; return; }
    switch (type) {
    case kQrtrHello:
        gSens.remoteNode = srcNode;
        if (!gSens.helloSent) {
            if (qrtrCtrl(kQrtrHello, nullptr) == 0) gSens.helloSent = true;
        }
        gSens.helloReceived = true;
        { gSens.stage = 3; cai_step(2,3); }
        qrtrAnnounceLocal();
        break;
    case kQrtrNewServer:
    case kQrtrDelServer:
        if (size >= 20u) handleRemoteServer(data + 4u, type == kQrtrNewServer);
        break;
    case kQrtrNewLookup:
        if (size >= 12u) {
            gSens.lookupReqs++;
            gSens.lastLookupSvc = le32(data + 4u);
            gSens.lastLookupInst = le32(data + 8u);
            if (gSens.lastLookupSvc == kServlocService) {
                const uint32_t wLoc[4] = { kServlocService, kServlocInstance, kLocalNode, kLocatorPort };
                qrtrCtrl(kQrtrNewServer, wLoc);
            }
        }
        break;
    case kQrtrBye:
        opdLight.reset();
        if (gSens.sscFound) __atomic_add_fetch(&poseEpoch,1u,__ATOMIC_RELEASE);
        gSens.remoteCount = 0;
        gSens.helloReceived = false;
        gSens.sscFound = false;
        break;
    default:
        break;
    }
}

void publishClamshell(bool closed)
{
    if (IOService *plat = IOService::getPlatform()) {
        plat->setProperty("AppleClamshellState", closed ? kOSBooleanTrue : kOSBooleanFalse);
    }
}

void initHallGpio()
{
    IODeviceMemory *mem = IODeviceMemory::withRange(kTlmmBase + static_cast<uint64_t>(kHallGpio) * 0x1000ULL, 0x1000ULL);
    if (!mem) return;
    gSens.hallMap = OSSharedPtr<IOMemoryMap>(mem->map(kIOMapAnywhere | kIOMapInhibitCache), OSNoRetain);
    mem->release();
    if (!gSens.hallMap) return;
    gSens.hallVa = static_cast<uintptr_t>(gSens.hallMap->getVirtualAddress());
    gSens.hallCfg = *reinterpret_cast<volatile uint32_t *>(gSens.hallVa + 0x00u);
    const uint32_t raw = *reinterpret_cast<volatile uint32_t *>(gSens.hallVa + 0x04u) & 1u;
    gSens.hallBootRaw = raw;
    gSens.hallRaw = raw;
    gSens.hallStableRaw = raw;
    gSens.hallClosed = 0u; // Never force-sleep at boot; only transition away from boot-open state
    publishClamshell(false);
}

void pollHallGpio()
{
    if (!gSens.hallVa) return;
    const uint32_t raw = *reinterpret_cast<volatile uint32_t *>(gSens.hallVa + 0x04u) & 1u;
    gSens.hallRaw = raw;
    if (raw == gSens.hallStableRaw) {
        gSens.hallDebounce = 0u;
        return;
    }
    if (++gSens.hallDebounce < 3u) return;
    gSens.hallDebounce = 0u;
    gSens.hallStableRaw = raw;
    gSens.hallChanges++;
    // ROHM bu52053nvx is active-low open-drain (1=open, 0=magnet near/closed)
    const bool closed = (raw == 0u);
    gSens.hallClosed = closed ? 1u : 0u;
    publishClamshell(closed);
    if (__atomic_load_n(&gSens.hallSleepEnabled, __ATOMIC_ACQUIRE) && opd2404_display_sleep_request) {
        opd2404_display_sleep_request(closed);
    }
}

struct SensorMaintenance {
    uint64_t nextHallMs;
    uint32_t hallEvents;
    bool wasAsleep;
    void run(bool asleep, uint64_t now, uint64_t &next) {
        if (gSens.hallVa) {
            // SEE is only a hint. Confirm GPIO66 polarity and preserve three
            // spaced samples, even if several Hall indications arrive together.
            const uint32_t events=gSens.sens[kSensHall].events;
            if (now>=nextHallMs || (!gSens.hallDebounce &&
                (events!=hallEvents || wasAsleep!=asleep))) {
                pollHallGpio();
                nextHallMs=now+(asleep && !gSens.hallDebounce ? 1000u : 50u);
                hallEvents=events;
                wasAsleep=asleep;
            }
            if (nextHallMs<next) next=nextHallMs;
        }
        if (!asleep && opdLight.pending && opd2404_als_hid_update) {
            opdLight.deliver(now);
            if (opdLight.pending && opdLight.nextTry>now && opdLight.nextTry<next) next=opdLight.nextTry;
        }
    }
};

// Runs on the existing SEE consumer only. No new timer or sleeping polls.
// Discovering a hall or light sensor tells us nothing about the IMU.
struct SensorRecovery {
    uint32_t discoveries=0, tries[4]={}, latest[4]={};
    uint64_t last[4]={};
    template<class Slots> bool discovery(uint64_t now,uint64_t queried,const Slots &s){
        if(discoveries>=2 || now<queried || now-queried<8000)return false;
        if(s[1].hasSuid && s[2].hasSuid && s[3].hasSuid)return false;
        ++discoveries;
        return true;
    }
    template<class Slot> bool retry(unsigned i,uint64_t now,uint64_t queried,const Slot &s){
        if(!i || i>3 || !s.hasSuid || !s.subSent || s.batch.pending || s.batch.batched)return false;
        if(s.events!=latest[i]){latest[i]=s.events;tries[i]=0;last[i]=now;return false;}
        const uint64_t activity=s.events?s.lastMs:queried;
        if(now<activity || now-activity<2500 || now<last[i] ||
           now-last[i]<2500 || tries[i]>=2)return false;
        last[i]=now;
        ++tries[i];
        return true;
    }
};

static void opdClockTick(uint64_t now);

void sensorsThread(void *, wait_result_t)
{
    unsigned clockOption = 0;
    const bool clockTrial = PE_parse_boot_argn("opd-pmic-clock", &clockOption,
                                               sizeof(clockOption)) && clockOption == 1;
    thread_set_thread_name(current_thread(), "opd2404-sensors");
    { gSens.stage = 1; cai_step(2,1); }
    initHallGpio();



    uint32_t prevUp = 0, prevDown = 0;
    uint64_t rpcReadyMs = 0;
    bool requeriedSecond = false;
    SensorRecovery repair{};
    SensorMaintenance maintenance{};

    for (;;) {
        const uint32_t seen=__atomic_load_n(&sensorEpoch, __ATOMIC_SEQ_CST);
        const uint32_t up = __atomic_load_n(&gSens.linkUpEvent, __ATOMIC_ACQUIRE);
        const uint32_t down = __atomic_load_n(&gSens.linkDownEvent, __ATOMIC_ACQUIRE);
        if (down!=prevDown || up!=prevUp) {
            // Even an identical SUID denotes a new subscription after ADSP
            // reconnect. Do not carry batch transactions into a new session.
            for(auto &slot:gSens.sens) slot={};
            opdLight.reset();
            motionIdle={};
            repair={};
            rpcReadyMs=0;
            requeriedSecond=false;
            gSens.requeriedAfterRpc=false;
            gSens.triedAltMsgId=false;
            __atomic_add_fetch(&poseEpoch,1u,__ATOMIC_RELEASE);
        }
        if (down != prevDown) {
            prevDown = down;
            gSens.linkDowns++;
            gSens.helloSent = false;
            gSens.helloReceived = false;
            gSens.remoteCount = 0;
            gSens.sscFound = false;
            gSens.suidQueried = false;
            { gSens.stage = 1; cai_step(2,1); }
        }
        if (up != prevUp) {
            prevUp = up;
            gSens.linkUps++;
            gSens.helloSent = false;
            gSens.helloReceived = false;
            gSens.remoteNode = kQrtrNodeBroadcast;
            gSens.remoteCount = 0;
            gSens.sscFound = false;
            gSens.suidQueried = false;
            { gSens.stage = 2; cai_step(2,2); }
            if (opd2404_adsp_qrtr_set_active) opd2404_adsp_qrtr_set_active(true);
            if (qrtrCtrl(kQrtrHello, nullptr) == 0) gSens.helloSent = true;
        }

        // Bound one drain pass so a continuous producer cannot postpone
        // display transitions. Any refill advances sensorEpoch.
        for (unsigned n=0;n<kRxRingSlots;++n) {
            static uint8_t pkt[kQrtrMaxPkt];
            uint32_t len = 0;
            IOSimpleLockLock(gSens.rxLock);
            if (gSens.rxCount) {
                auto &slot = gSens.rxRing[gSens.rxHead];
                len = slot.len;
                memcpy(pkt, slot.data, len);
                gSens.rxHead = (gSens.rxHead + 1u) % kRxRingSlots;
                gSens.rxCount--;
            }
            IOSimpleLockUnlock(gSens.rxLock);
            if (!len) break;
            processQrtrPacket(pkt, len);
        }

        const uint64_t now = nowMs();

        const int rpcStage = opd2404_fastrpc_stage ? opd2404_fastrpc_stage() : 0;

        if (rpcStage >= 5 && !rpcReadyMs) rpcReadyMs = now;

        // Once SEE (0x190) is announced, query SUIDs for all physical sensors
        if (gSens.sscFound) {
            if (!gSens.suidQueried) {
                queryAllSuids();
            } else if (!gSens.requeriedAfterRpc && rpcReadyMs && now > rpcReadyMs + 5000ULL) {
                gSens.requeriedAfterRpc = true;
                bool anySuid = false;
                for (unsigned i = 0; i < kSensCount; ++i) if (gSens.sens[i].hasSuid) anySuid = true;
                if (!anySuid) {
                    if (opd2404_adsp_qrtr_set_active) opd2404_adsp_qrtr_set_active(true);
                    IOSleep(10);
                    queryAllSuids();
                }
            } else if (gSens.requeriedAfterRpc && !requeriedSecond && rpcReadyMs && now > rpcReadyMs + 12000ULL) {
                requeriedSecond = true;
                bool anySuid = false;
                for (unsigned i = 0; i < kSensCount; ++i) if (gSens.sens[i].hasSuid) anySuid = true;
                if (!anySuid) {
                    if (opd2404_adsp_qrtr_set_active) opd2404_adsp_qrtr_set_active(true);
                    IOSleep(10);
                    queryAllSuids();
                }
            } else if (!gSens.triedAltMsgId && now > gSens.suidQueryMs + 6000ULL) {
                bool anySuid = false;
                for (unsigned i = 0; i < kSensCount; ++i) if (gSens.sens[i].hasSuid) anySuid = true;
                gSens.triedAltMsgId = true;
                if (!anySuid && gSens.sscInds == 0u) {
                    gSens.useVarintMsgId = !gSens.useVarintMsgId;
                    queryAllSuids();
                } else if (anySuid) {
                    // If ALS on-change got no events after 2.5s, try 2 Hz streaming
                    if (gSens.sens[kSensAls].hasSuid && !gSens.sens[kSensAls].events && !gSens.sens[kSensAls].subFallback) {
                        gSens.sens[kSensAls].subFallback = true;
                        subscribeSensor(kSensAls, true);
                    }
                    if (opd2404_adsp_qrtr_set_active) opd2404_adsp_qrtr_set_active(false);
                }
            } else if (gSens.triedAltMsgId && now > gSens.suidQueryMs + 15000ULL) {
                if (opd2404_adsp_qrtr_set_active) opd2404_adsp_qrtr_set_active(false);
            }
        }

        uint64_t next=now+2000;
        if(gSens.sscFound)for(unsigned i=0;i<kSensCount;++i){
            const auto &slot=gSens.sens[i];
            if(slot.hasSuid && !slot.subSent && slot.failures && slot.failures<4 && now>=slot.retryMs)
                subscribeSensor(i,slot.subFallback);
            if(slot.hasSuid && !slot.subSent && slot.failures && slot.failures<4 && slot.retryMs<next)
                next=slot.retryMs;
        }
        const bool dispAsleep = opd2404_gop_asleep();
        if (gSens.sscFound && gSens.suidQueried && !dispAsleep) {
            // A working ALS used to suppress retries for *all* missing IMU
            // channels. Issue only bounded requests on the existing wakeups.
            if(repair.discovery(now, gSens.suidQueryMs, gSens.sens))
                queryAllSuids();
            for(unsigned i=kSensAccel;i<=kSensMag;++i){
                auto &slot=gSens.sens[i];
                if(repair.retry(i,now,gSens.suidQueryMs,slot))subscribeSensor(i,false);
            }
        }
        updateMotionBatch(dispAsleep,now,next);
        maintenance.run(dispAsleep,now,next);
        if (clockTrial) opdClockTick(now);
        const uint64_t end=nowMs();
        if (next>end) waitSensors(seen,static_cast<uint32_t>(next-end));
    }
}

} // namespace

extern "C" void cai_standby_changed(void)
{
    __atomic_add_fetch(&poseEpoch,1u,__ATOMIC_RELEASE);
    signalSensors();
    cai_cpu_display_changed();
    cai_gpu_display_changed();
    cai_audio_display_changed();
    cai_wifi_display_changed();
}

extern "C" void opd2404_sensors_start(void)
{
    unsigned initial = 0;
    if (!__atomic_compare_exchange_n(&gSensStarted, &initial, 1u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return;
    gSens.rxLock = IOSimpleLockAlloc();
    gSens.rxRing = IONewZero(RxSlot, kRxRingSlots);
    if (!gSens.rxLock || !gSens.rxRing) {
        { gSens.stage = -1; cai_step(2,-1); }
        return;
    }
    if (opd2404_adsp_qrtr_attach) {
        opd2404_adsp_qrtr_attach(onQrtrState, onQrtrRx, nullptr);
    }
    if (opd2404_fastrpc_start) {
        opd2404_fastrpc_start();
    }
    thread_t th = THREAD_NULL;
    if (kernel_thread_start(sensorsThread, nullptr, &th) == KERN_SUCCESS)
        thread_deallocate(th);
    else
        { gSens.stage = -2; cai_step(2,-2); }
}

extern "C" int32_t opd2404_sensors_get_lux_mlux(void)
{
    return opdLight.read();
}

extern "C" int opd2404_sensors_hall_closed(void)
{
    return static_cast<int>(gSens.hallClosed);
}

extern "C" int opd2404_sensors_get_hall_sleep(void)
{
    return __atomic_load_n(&gSens.hallSleepEnabled, __ATOMIC_ACQUIRE);
}

extern "C" void opd2404_sensors_set_hall_sleep(int enable)
{
    __atomic_store_n(&gSens.hallSleepEnabled, enable ? 1 : 0, __ATOMIC_RELEASE);
}

extern "C" unsigned opd2404_sensors_report(char *out, size_t room)
{
    const int32_t st = gSens.stage;
    if (!st) return 0;
    char glinkUnk[96]{};
    if (opd2404_adsp_glink_unknown_names) opd2404_adsp_glink_unknown_names(glinkUnk, sizeof(glinkUnk));
    int n = snprintf(
        out, room,
        "OPD2404 sensors: stage=%d hall_gpio66=(cfg=0x%x boot=%u raw=%u closed=%u chg=%u sleep_en=%d)\n"
        "  qrtr: up=%u/%u hello=%u/%u node=%d rx=%u(data=%u,bad=%u,drop=%u) tx=%u(fail=%u) loc=%u/%u lkp=%u(%x:%x) svcs=%u glink_unk='%s'\n"
        "  ssc(0x190): found=%u(%u:%u) vid=%u req=%u resp=%u(err=%u,last=0x%x) ind=%u(qmi=0x%x,tlv=%u,evt=%u,suid=0x%llx) reg=%u all=%u cid=0x%llx\n"
        "  als(tcs3701): suid=%u ev=%u mlux=%d raw=%d st=%u\n"
        "  accel(icm4x607): suid=%u ev=%u m_s2_milli=(%d,%d,%d) st=%u\n"
        "  gyro(icm4x607): suid=%u ev=%u rad_s_milli=(%d,%d,%d) st=%u\n"
        "  mag(mmc56x3x): suid=%u ev=%u uT_milli=(%d,%d,%d) st=%u\n"
        "  hall_see(bu52053): suid=%u ev=%u val=%d st=%u\n",
        st, gSens.hallCfg, gSens.hallBootRaw, gSens.hallRaw, gSens.hallClosed, gSens.hallChanges,
        __atomic_load_n(&gSens.hallSleepEnabled, __ATOMIC_ACQUIRE),
        gSens.linkUps, gSens.linkDowns, gSens.helloSent ? 1u : 0u, gSens.helloReceived ? 1u : 0u,
        gSens.helloReceived ? static_cast<int>(gSens.remoteNode) : -1,
        gSens.qrtrRx, gSens.qrtrData, gSens.qrtrBad, gSens.rxDrops, gSens.qrtrTx, gSens.qrtrTxFail,
        gSens.locReqs, gSens.locAns, gSens.lookupReqs, gSens.lastLookupSvc, gSens.lastLookupInst, gSens.remoteCount,
        glinkUnk,
        gSens.sscFound ? 1u : 0u, gSens.sscNode, gSens.sscPort, gSens.useVarintMsgId ? 1u : 0u,
        gSens.sscReqs, gSens.sscResps, gSens.sscRespErrs, gSens.sscLastResp, gSens.sscInds,
        static_cast<unsigned>(gSens.lastIndQmi), gSens.lastIndTlvLen, gSens.lastIndEvtMsgId,
        static_cast<unsigned long long>(gSens.lastIndSuidLo), gSens.regSuidFound, gSens.allSuidCount,
        static_cast<unsigned long long>(gSens.sscClientId),
        gSens.sens[kSensAls].hasSuid ? 1u : 0u, gSens.sens[kSensAls].events,
        gSens.sens[kSensAls].valMilli[0], gSens.sens[kSensAls].valMilli[1], gSens.sens[kSensAls].status,
        gSens.sens[kSensAccel].hasSuid ? 1u : 0u, gSens.sens[kSensAccel].events,
        gSens.sens[kSensAccel].valMilli[0], gSens.sens[kSensAccel].valMilli[1], gSens.sens[kSensAccel].valMilli[2], gSens.sens[kSensAccel].status,
        gSens.sens[kSensGyro].hasSuid ? 1u : 0u, gSens.sens[kSensGyro].events,
        gSens.sens[kSensGyro].valMilli[0], gSens.sens[kSensGyro].valMilli[1], gSens.sens[kSensGyro].valMilli[2], gSens.sens[kSensGyro].status,
        gSens.sens[kSensMag].hasSuid ? 1u : 0u, gSens.sens[kSensMag].events,
        gSens.sens[kSensMag].valMilli[0], gSens.sens[kSensMag].valMilli[1], gSens.sens[kSensMag].valMilli[2], gSens.sens[kSensMag].status,
        gSens.sens[kSensHall].hasSuid ? 1u : 0u, gSens.sens[kSensHall].events,
        gSens.sens[kSensHall].valMilli[0], gSens.sens[kSensHall].status);
    if (n <= 0 || static_cast<size_t>(n) >= room) return 0;
    size_t pos = static_cast<size_t>(n);
    if (opd2404_als_hid_stats && pos + 64 < room) {
        uint32_t stHid = 0, reps = 0, errs = 0, gets = 0, sets = 0, mlux = 0;
        opd2404_als_hid_stats(&stHid, &reps, &errs, &gets, &sets, &mlux);
        int w = snprintf(out + pos, room - pos,
                         "  als_hid: started=%u reports=%u errors=%u feat_get=%u feat_set=%u last_mlux=%u\n",
                         stHid, reps, errs, gets, sets, mlux);
        if (w > 0 && static_cast<size_t>(w) < room - pos) pos += static_cast<size_t>(w);
    }
    if (opd2404_fastrpc_report && pos + 32 < room) {
        pos += opd2404_fastrpc_report(out + pos, room - pos);
    }
    if (gSens.remoteCount && pos + 16 < room) {
        int w = snprintf(out + pos, room - pos, "  qrtr_svcs:");
        if (w > 0) pos += static_cast<size_t>(w);
        for (uint32_t i = 0; i < gSens.remoteCount && pos + 20 < room; ++i) {
            w = snprintf(out + pos, room - pos, " %x:%x", gSens.remote[i].service, gSens.remote[i].instance);
            if (w > 0) pos += static_cast<size_t>(w);
        }
        if (pos + 2 < room) { out[pos++] = '\n'; out[pos] = 0; }
    }
    if (gSens.lastIndRawLen && pos + 20 < room) {
        int w = snprintf(out + pos, room - pos, "  ind_raw:");
        if (w > 0) pos += static_cast<size_t>(w);
        for (uint32_t i = 0; i < gSens.lastIndRawLen && pos + 4 < room; ++i) {
            w = snprintf(out + pos, room - pos, " %02x", gSens.lastIndRaw[i]);
            if (w > 0) pos += static_cast<size_t>(w);
        }
        if (pos + 2 < room) { out[pos++] = '\n'; out[pos] = 0; }
    }
    return static_cast<unsigned>(pos);
}

extern "C" void cai_sensor_status(){
    uint32_t started=0,reports=0,errors=0,gets=0,sets=0;
    if(opd2404_als_hid_stats)opd2404_als_hid_stats(&started,&reports,&errors,&gets,&sets,nullptr);
    IOLog("cai-sns: stage=%d events=%u/%u/%u/%u/%u\n",gSens.stage,gSens.sens[0].events,gSens.sens[1].events,
        gSens.sens[2].events,gSens.sens[3].events,gSens.sens[4].events);
    IOLog("cai-sns: hall=%u/%u/%u/%u als=%u/%u/%u/%u/%u errors=%u\n",unsigned(gSens.hallVa!=0),
        gSens.hallRaw,gSens.hallClosed,gSens.hallChanges,started,reports,errors,gets,sets,gSens.sscRespErrs);
}

extern "C" uint32_t cai_pose_epoch(){return __atomic_load_n(&poseEpoch,__ATOMIC_ACQUIRE);}
extern "C" uint64_t cai_sensor_metric(unsigned n) {
    if(n<5)return __atomic_load_n(&gSens.sens[n].events,__ATOMIC_RELAXED);
    if(n>=8 && n<kSensCount+3)return __atomic_load_n(&gSens.sens[n-3].events,__ATOMIC_RELAXED);
    if(n==5)return uint32_t(__atomic_load_n(&gSens.stage,__ATOMIC_RELAXED));
    if(n==6)return uint32_t(opd2404_fastrpc_stage?opd2404_fastrpc_stage():0);
    return cai_pose_epoch();
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Read-only PMK8550 counter. Adapted from caihong PadBoardClock.cpp.
// Neither the clock peripheral nor the SDAM is ever programmed.
/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* The sheng board's wall clock, as register and arithmetic code a host test can run against a model of the SPMI PMIC arbiter
 * (tests/boardclock_host.c); BoardClock.cpp maps the arbiter and registers the clock.
 *
 * The PMK8550 has a real-time clock: a 32-bit seconds counter at 0x48 to 0x4b of peripheral 0x61 of SID 0, running while bit 7 of its
 * control register 0x46 is set (pmk8550.dtsi rtc@6100 "qcom,pmk8350-rtc"; rtc-pm8xxx.c pmk8350_regs: ctrl 0x6146, read 0x6148). The
 * counter is not wall time: it counts from the PMIC's last reset, and this side must not set it (the device tree does not allow
 * setting the time, and the peripheral's write registers are left alone). Wall time is the counter plus an offset, and Linux keeps
 * that offset for this board in four bytes, little endian, at 0xbc of the second SDAM (SID 0, peripheral 0x71): the "offset" nvmem
 * cell of sm8550-xiaomi-sheng.dts (rtc-offset@bc in pmk8550_sdam_2), read and written by rtc-pm8xxx.c as time = counter + offset.
 * The same SDAM holds the reboot reason byte at 0x48 that BootResetCore.h writes. An offset of 0 means none was stored.
 *
 * Both peripherals are reached through the arbiter's version 7 register layout (BootResetCore.h). A read goes through this execution
 * environment's observer channel and is allowed for every peripheral; a write goes through the peripheral's own channel and is
 * allowed only to the execution environment its ownership register names, which is the rule spmi-pmic-arb.c enforces before a write.
 * One command moves up to four bytes: the byte count less one in the command word's low bits and the bytes in the data register,
 * first byte lowest (spmi-pmic-arb.c pmic_arb_read_data, pmic_arb_write_data), so the cell changes in a single transfer. */
#ifndef SHENG_BOARD_CLOCK_H
#define SHENG_BOARD_CLOCK_H
#include <stdint.h>
#ifdef KERNEL
#include <libkern/libkern.h>
#else
#include <stdio.h>
#endif
// SPDX-License-Identifier: MIT
// Reboot-into-fastboot control for the sheng board: one byte of the PMIC's SDAM scratch memory (the cell the stock bootloader reads as the
// reboot reason) written through the SPMI PMIC arbiter, then a PSCI SYSTEM_RESET. The register facts are the SM8550 devicetree's
// (arbiter "core" 0xc400000, "chnls" 0xc500000, "obsrvr" 0xc440000, "cnfg" 0xc42d000, EE 0; SDAM at PMIC SID 0 register 0x7100, reboot-reason
// cell at byte 0x48 bits 7:1, bootloader = 2) and the arbiter's version-7 layout as the mainline driver documents it.
// The core is pure register-pointer code so a host test can drive it against a software model of the arbiter.
#ifndef BOOT_RESET_CORE_H
#define BOOT_RESET_CORE_H
#ifndef BOOT_RESET_CORE_TYPES
#include <stdint.h>
#endif

enum {
  BR_VERSION_V7_MIN = 0x70000000u, BR_VERSION_V8_MIN = 0x80000000u,
  BR_FEATURES = 0x04, BR_FEATURES_APIDS_MASK = 0x7ffu,
  BR_APID_MAP = 0x2000,                     // core + 0x2000 + 4*apid: bits 19:8 PPID, bit 24 IRQ owner
  BR_CNFG_OWNER = 0x00,                     // cnfg + 4*apid: bits 2:0 the EE allowed to write the APID
  BR_OBS_EE_STRIDE = 0x8000, BR_OBS_APID_STRIDE = 0x20,   // observer (read) channels: 0x8000*EE + 0x20*APID
  BR_CHNL_APID_STRIDE = 0x1000,             // read/write channels: 0x1000*APID
  BR_CMD = 0x00, BR_STATUS = 0x08, BR_WDATA0 = 0x10, BR_RDATA0 = 0x18,
  BR_OP_EXT_WRITEL = 0, BR_OP_EXT_READL = 1,
  BR_STATUS_DONE = 1u << 0, BR_STATUS_ERRORS = 0xeu,      // bits 1..3: failed, denied, dropped
  BR_SDAM_PPID = 0x071, BR_REBOOT_CELL = 0x48,
  BR_REBOOT_MASK = 0xfe, BR_REBOOT_SHIFT = 1, BR_REBOOT_BOOTLOADER = 2,
  BR_POLLS = 100000,
  BR_WDT_CONTROL = 0x86000005u, BR_WDT_STATUS = 0x86000006u,
  BR_WDT_PING = 0x86000007u, BR_WDT_SET_TIME = 0x86000008u,
  BR_WDT_ENABLE = 3, BR_WDT_DISABLE = 2, BR_WDT_TIMEOUT_MS = 30000
};
struct br_arbiter {
  volatile uint32_t *core;   // 0x3000 bytes
  volatile uint32_t *cnfg;   // 0x4000 bytes
  uint8_t ee;
};
struct br_found {uint32_t version, apids; int apid, owner;};

static inline uint32_t br_cmd(uint8_t op, uint8_t byte_addr, uint8_t bc) {return ((uint32_t)op << 27) | ((uint32_t)byte_addr << 4) | (bc & 7u);}

// Version, APID count and the APID that serves the SDAM peripheral for this EE. 0 on success; every refusal has its own code.
static inline int br_wait(volatile uint32_t *base) {
  for (unsigned n = 0; n < BR_POLLS; ++n) {
    uint32_t s = base[BR_STATUS / 4];
    if (s & BR_STATUS_DONE) return (s & BR_STATUS_ERRORS) ? 2 : 0;
  }
  return 1;
}
// One byte of the peripheral through the observer channel of this EE. obs/chn point at the channel bases (not the apid's channel).

#endif


enum {
    BC_RTC_PPID = 0x061, BC_RTC_CONTROL = 0x46, BC_RTC_RUNNING = 0x80, BC_RTC_COUNTER = 0x48,
    BC_SDAM_PPID = 0x071, BC_OFFSET_CELL = 0xbc,
    BC_READ_TRIES = 4,
    BC_EARLIEST = 1672531200,      /* 2023-01-01 00:00 UTC: no wall time stored on this hardware is older than the hardware */
    BC_SET_BACK = 86400            /* a stored time may be this far after the time being set (a clock set slightly back) */
};
/* Results. The arbiter's own failures are 1 (no answer) and 2 (the transfer failed, was denied or dropped), as br_wait returns them. */
enum {
    BC_OK = 0,
    BC_UNSTABLE = 3,       /* no two reads in a row agreed */
    BC_EMPTY = 4,          /* the cell holds no offset */
    BC_RANGE = 5,          /* the time does not fit the 32-bit seconds the counter and the cell share */
    BC_STOPPED = 6,        /* the counter is not running */
    BC_NOT_OWNER = 7,      /* the cell's peripheral belongs to another execution environment */
    BC_MISMATCH = 8,       /* the cell read back differs from what was written */
    BC_FOREIGN = 9,        /* the cell holds something that is not an offset */
    BC_CURRENT = 10,       /* the cell already holds this offset */
    BC_NOT_TRIED = 0xff
};

/* A host test replaces the command write to run its model of the arbiter at that moment. */
#ifndef BC_COMMAND
#define BC_COMMAND(channel, word) ((channel)[BR_CMD / 4] = (word))
#endif

/* The APID of a peripheral (SID << 8 | peripheral) and the execution environment that owns it: the mapping this side owns when there
 * are several, as BootResetCore.h br_find chooses. Returns -1 when the arbiter maps no such peripheral. */
static inline int bc_find(const struct br_arbiter *a, uint32_t apids, uint32_t ppid, int *owner)
{
    int found = -1;
    for (uint32_t i = 0; i < apids; ++i) {
        const uint32_t map = a->core[(BR_APID_MAP + 4 * i) / 4];
        if (!map || ((map >> 8) & 0xfff) != ppid) continue;
        const int o = (int)(a->cnfg[(BR_CNFG_OWNER + 4 * i) / 4] & 7u);
        if (found < 0 || o == a->ee) {found = (int)i; *owner = o;}
    }
    return found;
}

/* One to four bytes of a peripheral through the observer channel, the first byte in the low bits. obs is the observer base. */
static inline int bc_read(volatile uint32_t *obs, const struct br_arbiter *a, int apid, uint8_t byte_addr, unsigned bytes, uint32_t *value)
{
    volatile uint32_t *ch = obs + (BR_OBS_EE_STRIDE * a->ee + BR_OBS_APID_STRIDE * (uint32_t)apid) / 4;
    BC_COMMAND(ch, br_cmd(BR_OP_EXT_READL, byte_addr, (uint8_t)(bytes - 1)));
    const int rc = br_wait(ch);
    if (rc) return rc;
    const uint32_t data = ch[BR_RDATA0 / 4];
    *value = bytes >= 4 ? data : data & ((1u << (8 * bytes)) - 1);
    return BC_OK;
}
/* The same value from two reads in a row. A second user of the same observer channel (the boot log samples these peripherals too)
 * could put its own transfer between a command and its data; two equal answers rule that out. */
static inline int bc_read_stable(volatile uint32_t *obs, const struct br_arbiter *a, int apid, uint8_t byte_addr, unsigned bytes, uint32_t *value)
{
    uint32_t previous = 0, next = 0;
    int rc = bc_read(obs, a, apid, byte_addr, bytes, &previous);
    for (unsigned i = 1; !rc && i < BC_READ_TRIES; ++i) {
        rc = bc_read(obs, a, apid, byte_addr, bytes, &next);
        if (rc) break;
        if (next == previous) {*value = next; return BC_OK;}
        previous = next;
    }
    return rc ? rc : BC_UNSTABLE;
}
/* The seconds counter. The PMIC does not latch the four bytes, so a read that straddles a carry is wrong in the upper bytes; like
 * rtc-pm8xxx.c this reads again, and takes the second of two reads that are equal or one second apart. */
static inline int bc_counter(volatile uint32_t *obs, const struct br_arbiter *a, int apid, uint32_t *seconds)
{
    uint32_t control = 0, previous = 0, next = 0;
    int rc = bc_read_stable(obs, a, apid, BC_RTC_CONTROL, 1, &control);
    if (rc) return rc;
    if (!(control & BC_RTC_RUNNING)) return BC_STOPPED;
    rc = bc_read(obs, a, apid, BC_RTC_COUNTER, 4, &previous);
    for (unsigned i = 1; !rc && i < BC_READ_TRIES; ++i) {
        rc = bc_read(obs, a, apid, BC_RTC_COUNTER, 4, &next);
        if (rc) break;
        if (next - previous <= 1) {*seconds = next; return BC_OK;}
        previous = next;
    }
    return rc ? rc : BC_UNSTABLE;
}


#endif

namespace cai_rtc {
br_arbiter arbiter{};
volatile uint32_t *observer;
int rtc = -1;
uint8_t busy;
volatile uint32_t *mapWindow(uint64_t base, uint32_t bytes)
{
    auto *memory = IODeviceMemory::withRange(base, bytes);
    auto *mapping = memory ? memory->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    OSSafeReleaseNULL(memory);
    return mapping ? reinterpret_cast<volatile uint32_t *>(mapping->getVirtualAddress()) : nullptr;
}

int readCounter(uint32_t *value)
{
    if (rtc < 0) {
        if (!arbiter.core) arbiter.core = mapWindow(0xc400000, 0x3000);
        if (!arbiter.cnfg) arbiter.cnfg = mapWindow(0xc42d000, 0x4000);
        if (!arbiter.core || !arbiter.cnfg) return BC_NOT_TRIED;
        const uint32_t version = arbiter.core[0];
        const uint32_t count = arbiter.core[BR_FEATURES / 4] & BR_FEATURES_APIDS_MASK;
        if (version < BR_VERSION_V7_MIN || version >= BR_VERSION_V8_MIN || !count || count > 1024)
            return BC_NOT_TRIED;
        if (!observer) observer = mapWindow(0xc440000, (count * BR_OBS_APID_STRIDE + 0xfff) & ~0xfffu);
        if (!observer) return BC_NOT_TRIED;
        int owner = -1;
        rtc = bc_find(&arbiter, count, BC_RTC_PPID, &owner);
        if (rtc < 0) return BC_NOT_TRIED;
    }
    return bc_counter(observer, &arbiter, rtc, value);
}

}
extern "C" int cai_rtc_counter(uint32_t *value) {
    using namespace cai_rtc;
    if (!value || __atomic_test_and_set(&busy, __ATOMIC_ACQUIRE)) return BC_NOT_TRIED;
    const int result=readCounter(value);
    __atomic_clear(&busy,__ATOMIC_RELEASE);
    return result;
}

// Optional OPD2404 user clock. The running PMIC maintains whole seconds across
// warm reboots. The wall clock and the system uptime are not an epoch source.
#include <sys/sysctl.h>
#include <sys/errno.h>
#include <mach/mach_time.h>
extern "C" uint64_t cai_clock_metric(unsigned);
extern "C" int kernel_sysctlbyname(const char *, void *, size_t *, void *, size_t);

namespace {
constexpr uint64_t opdRtcUsecs = 1000000ULL;
enum { opdSeconds, opdUsecs, opdResolution };
struct OpdRtcSample {
    uint32_t raw, epoch;
    uint64_t absolute, continuous;
};
static OpdRtcSample opdRtcPublished;
static uint32_t opdRtcSeq;

// The SEE thread is the only publisher. No reader issues traffic to the
// observer, waits for the bus, or holds a lock during SYSCTL_OUT.
static void opdPublishClock(OpdRtcSample sample)
{
    __atomic_fetch_add(&opdRtcSeq, 1u, __ATOMIC_ACQ_REL);
    __atomic_store_n(&opdRtcPublished.raw, sample.raw, __ATOMIC_RELAXED);
    __atomic_store_n(&opdRtcPublished.epoch, sample.epoch, __ATOMIC_RELAXED);
    __atomic_store_n(&opdRtcPublished.absolute, sample.absolute, __ATOMIC_RELAXED);
    __atomic_store_n(&opdRtcPublished.continuous, sample.continuous, __ATOMIC_RELAXED);
    __atomic_fetch_add(&opdRtcSeq, 1u, __ATOMIC_RELEASE);
}

static uint64_t opdRtcNs(uint64_t ticks)
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(ticks, &ns);
    return ns;
}

static int opdReadClock SYSCTL_HANDLER_ARGS
{
    if (req->newptr || req->newlen) return EPERM;
    const uint32_t seq = __atomic_load_n(&opdRtcSeq, __ATOMIC_ACQUIRE);
    // userland_sysctl repeats EAGAIN without a wait or retry bound.
    if (seq & 1u) return EIO;
    const uint32_t raw = __atomic_load_n(&opdRtcPublished.raw, __ATOMIC_RELAXED);
    const uint32_t epoch = __atomic_load_n(&opdRtcPublished.epoch, __ATOMIC_RELAXED);
    const uint64_t stamp = __atomic_load_n(&opdRtcPublished.absolute, __ATOMIC_RELAXED);
    const uint64_t sampled = __atomic_load_n(&opdRtcPublished.continuous, __ATOMIC_RELAXED);
    const uint64_t now = mach_continuous_time();
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (seq != __atomic_load_n(&opdRtcSeq, __ATOMIC_ACQUIRE) || !raw ||
        epoch != cai_pose_epoch() || now < sampled || opdRtcNs(now - sampled) > 250000000ULL)
        return EIO;
    // 24A446 AppleSPMIPMU: oldlen <= 8 returns just the elapsed usecs.
    // A longer request returns that value paired with a real mach sample.
    const uint64_t pair[] = {uint64_t(raw) * opdRtcUsecs, stamp};
    const int rc = arg2 == opdSeconds ? SYSCTL_OUT(req, &raw, sizeof(raw)) :
        arg2 == opdResolution ? SYSCTL_OUT(req, &opdRtcUsecs, sizeof(opdRtcUsecs)) :
        SYSCTL_OUT(req, pair, req->oldlen > 8 ? sizeof(pair) : sizeof(pair[0]));
    return rc == EAGAIN ? EIO : rc;
}

// No CTLFLAG_KERN: the UTC sleep/wake path must never latch this optional
// low-resolution service as its always-available platform time source.
constexpr unsigned opdClockFlags = CTLFLAG_RD | CTLFLAG_LOCKED | CTLFLAG_NOAUTO;
SYSCTL_OID_MANUAL(_kern, OID_AUTO, monotonicclock, CTLTYPE_INT | opdClockFlags,
    nullptr, opdSeconds, opdReadClock, "IU", "PMIC elapsed seconds");
SYSCTL_OID_MANUAL(_kern, OID_AUTO, monotonicclock_rate_usecs, CTLTYPE_QUAD | opdClockFlags,
    nullptr, opdResolution, opdReadClock, "Q", "PMIC tick in microseconds");
SYSCTL_OID_MANUAL(_kern, OID_AUTO, monotonicclock_usecs, CTLTYPE_QUAD | opdClockFlags,
    nullptr, opdUsecs, opdReadClock, "Q", "PMIC elapsed microseconds");

static bool opdRegisterClock()
{
    struct Binding { sysctl_oid *oid; const char *name; };
    const Binding entries[] = {
        {&sysctl__kern_monotonicclock_rate_usecs, "kern.monotonicclock_rate_usecs"},
        {&sysctl__kern_monotonicclock, "kern.monotonicclock"},
        {&sysctl__kern_monotonicclock_usecs, "kern.monotonicclock_usecs"}
    };
    for (auto &item : entries) {
        size_t bytes = 0;
        if (item.oid->oid_number != OID_AUTO ||
            kernel_sysctlbyname(item.name, nullptr, &bytes, nullptr, 0) != ENOENT)
            return false;
    }
    unsigned count = 0;
    for (auto &item : entries) {
        sysctl_register_oid(item.oid);
        if (item.oid->oid_number < OID_AUTO_START) break;
        ++count;
        size_t bytes = 0;
        if (kernel_sysctlbyname(item.name, nullptr, &bytes, nullptr, 0) != EPERM) break;
        if (count == sizeof(entries) / sizeof(entries[0])) return true;
    }
    while (count) sysctl_unregister_oid(entries[--count].oid);
    return false;
}

static bool opdClockAgrees(OpdRtcSample start, OpdRtcSample point)
{
    if (!start.raw) return true;
    if (point.raw < start.raw || point.continuous < start.continuous) return false;
    const uint64_t ns = opdRtcNs(point.continuous - start.continuous);
    const uint64_t elapsed = uint64_t(point.raw-start.raw)*1000000000ULL;
    const uint64_t diff = elapsed > ns ? elapsed-ns : ns-elapsed;
    // Allow whole-second quantization, the bounded read window, and 1000
    // ppm of drift. A single jump must pass the short interval check too.
    return diff <= 1004000000ULL + ns/1000;
}

static void opdClockTick(uint64_t now)
{
    static bool registered, failed;
    static uint64_t next;
    static OpdRtcSample anchor, previous;
    if (failed || now < next) return;
    next = now + 100;
    // Source 3 requires a valid prior calendar record and an actual PMIC
    // sample at or beyond its last raw counter. Reject a new calibration.
    if (cai_clock_metric(0) != 3 || cai_clock_metric(1) != 1) {
        opdPublishClock({});
        return;
    }
    const uint32_t epoch = cai_pose_epoch();
    const uint64_t before = mach_absolute_time();
    uint32_t raw = 0;
    const int rc = cai_rtc_counter(&raw);
    const uint64_t after = mach_absolute_time();
    const uint64_t sampled = mach_continuous_time();
    // A true arbiter timeout is already bounded by BR_POLLS. Do not
    // repeat a failed transfer on each SEE wake. Contention is transient.
    if (rc && rc != BC_NOT_TRIED && rc != BC_UNSTABLE) {
        failed = true;
        opdPublishClock({});
        UNIXNU_FIX_FALLBACK("R5","Clock","PMIC","counter unavailable rc=%d",rc);
        return;
    }
    if (rc || epoch != cai_pose_epoch() || after < before || opdRtcNs(after-before) > 2000000ULL) {
        opdPublishClock({});
        return;
    }
    const OpdRtcSample point = {raw, epoch, before + (after-before)/2, sampled};
    if (!raw || raw == UINT32_MAX || !opdClockAgrees(anchor,point) ||
        !opdClockAgrees(previous,point)) {
        failed = true;
        opdPublishClock({});
        UNIXNU_FIX_FALLBACK("R5","Clock","PMIC","invalid elapsed counter");
        return;
    }
    if (!anchor.raw) anchor = point;
    previous = point;
    if (!registered) {
        if (raw == anchor.raw || opdRtcNs(sampled - anchor.continuous) < 1000000000ULL) return;
        if (!opdRegisterClock()) {
            failed = true;
            UNIXNU_FIX_FALLBACK("R5","Clock","PMIC","registration failed");
            return;
        }
        registered = true;
        UNIXNU_FIX_LOG("R5","Clock","user PMIC time ready resolution_us=1000000");
    }
    opdPublishClock(point);
}
} // namespace
