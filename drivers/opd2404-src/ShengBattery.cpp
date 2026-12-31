#include "PadGauge.h"
// SPDX-License-Identifier: BSD-2-Clause-Patent
// The battery as iOS reads it (boot argument battery=1, started by BatteryProbe.cpp; needs adsp=2): an IOPMPowerSource whose
// values come from the battery manager in the audio DSP over the PMIC GLINK channel (ShengBattmgr.c). powerd finds every IOPMPowerSource,
// reads CurrentCapacity/MaxCapacity, IsCharging, ExternalConnected, voltage, amperage and AdapterDetails and listens for the status change
// message updateStatus sends; the status bar, the lock screen's charging state and Settings > Battery follow from that.
//
// Design: everything runs on the service's work loop. The DSP thread's callbacks only copy a message into a small ring and signal an
// IOInterruptEventSource (no provider: a software event), so the DSP thread never waits for this driver. One request is in flight at a
// time; a 2 s timer gives up on an unanswered one. Battery notifications start a refresh at once, and a 60 s timer refreshes in any case
// (the fields that hardly change, every tenth time). Charging itself is the DSP firmware's; writes synchronize keyboard attachment and the input current
// limit on a computer's USB port (ShengBattmgr.c; boot argument usb-sdp-ma, 0 leaves the firmware's limit).
#include <IOKit/IOLib.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/pwr_mgt/IOPMPowerSource.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSSymbol.h>
#include <pexpert/pexpert.h>
#include <libkern/crypto/sha2.h>
#include <sys/random.h>
extern "C" {
#include "ShengAdsp.h"
#include "ShengBattmgr.h"
#include "ShengChargeAuth.h"
}

extern "C" void qcom_dwc3_vbus(int) __attribute__((weak_import));
// The USB-C owner (32779) shares this channel: QcomDwc3 asks what is on the cable over UCSI.
extern "C" uint32_t qcom_ucsi_start(uint8_t *) __attribute__((weak_import));
extern "C" uint32_t qcom_ucsi_receive(const uint8_t *, uint32_t, uint8_t *) __attribute__((weak_import));
extern "C" uint32_t qcom_ucsi_tick(uint8_t *) __attribute__((weak_import));
extern "C" bool qcom_ucsi_polling(void) __attribute__((weak_import));
extern "C" uint32_t qcom_ucsi_request_data_host(uint8_t *) __attribute__((weak_import));
extern "C" int qcom_ucsi_data_host(void) __attribute__((weak_import));
extern "C" bool qcom_ucsi_connection(uint32_t *, uint32_t *) __attribute__((weak_import));
extern "C" void qcom_ucsi_down(void);
extern "C" ShengAdspChannel *sheng_adsp_channel(const char *, uint32_t, uint32_t, int, const ShengAdspClient *, void *) __attribute__((weak_import));
extern "C" int sheng_adsp_send(ShengAdspChannel *, const void *, uint32_t) __attribute__((weak_import));
// [0] stage (1 class up, 2 channel registered, 3 channel up, 4 published; negative: the step that failed), [1] percent, [2] mV,
// [3] mA, [4] temperature (raw), [5] flags (bit 0 present, 1 external, 2 charging, 3 full, 4 notifications enabled), [6] refresh
// cycles, [7] answers, [8] timeouts | errors << 16, [9] notifications, [10] USB type (raw), [11] full mAh, [12] design mAh,
// [13] cycles, [14] messages dropped (ring full) | ignored << 16, [15] send refusals
extern "C" {extern volatile int32_t native_battery_stats[16];}
// The raw readings behind the values: [0] capacity property (hundredths of a percent), [1] gauge 1 remaining, [2] gauge 1 full, [3] gauge 2
// remaining, [4] gauge 2 full, [5] temperature property, [6] current property (uA, discharge positive), [7] valid field bits, [8] the field
// the last timeout skipped (-1 none)
extern "C" {volatile int32_t native_battery_raw[10];}
// The charger as the firmware reports it (-1 no reading): [0] USB online, [1] USB type, [2] adapter type, [3] the board's adapter type,
// [4] input current limit mA, [5] the most the port offers mA, [6] USB mV, [7] USB mA, [8] battery status, [9] charge type, [10] thermal
// level, [11] charge current mA, [12] adapter watts, [13] bits: 0 cell 1 authenticated, 1 cell 2, 2 PD adapter authenticated, 3 input
// suspended (each with bit +8 set when read), [14] limit sets | tries << 8 | port type << 16, [15] last limit result
extern "C" {volatile int32_t native_charger_stats[16];}
extern "C" {volatile int32_t native_charger_auth_stats[32];}

namespace {
// The keyboard thread only writes atomics. This service and its event source live for the platform lifetime.
volatile int gKeyboardAttached = -1;
IOInterruptEventSource *volatile gKeyboardInbox;
constexpr uint32_t kRequestMs = 2000, kRefreshMs = 60000, kSlowEvery = 10, kRing = 16, kMessage = 560;
uint64_t chargeNowMs() {uint64_t ns; absolutetime_to_nanoseconds(mach_absolute_time(), &ns); return ns / 1000000;}
void chargeRandom(void *bytes, uint32_t count) {read_random(bytes, count);}
void chargeHmac(const uint8_t *key, uint32_t keyBytes, const uint8_t *message, uint32_t bytes, uint8_t digest[32]) {
    uint8_t pad[64], inner[32];
    SHA256_CTX sha;
    for (unsigned i = 0; i < sizeof pad; ++i) pad[i] = (i < keyBytes ? key[i] : 0) ^ 0x36;
    SHA256_Init(&sha); SHA256_Update(&sha, pad, sizeof pad); SHA256_Update(&sha, message, bytes); SHA256_Final(inner, &sha);
    for (unsigned i = 0; i < sizeof pad; ++i) pad[i] ^= 0x36 ^ 0x5c;
    SHA256_Init(&sha); SHA256_Update(&sha, pad, sizeof pad); SHA256_Update(&sha, inner, sizeof inner); SHA256_Final(digest, &sha);
    bzero(pad, sizeof pad); bzero(inner, sizeof inner); bzero(&sha, sizeof sha);
}
const ShengChargeCrypto kChargeCrypto = {chargeRandom, chargeHmac};
}

class ShengBattery : public IOPMPowerSource {
    OSDeclareDefaultStructors(ShengBattery)
    IOWorkLoop *loop = nullptr;
    IOTimerEventSource *request = nullptr, *refresh = nullptr;
    IOInterruptEventSource *inbox = nullptr;
    IOSimpleLock *ringLock = nullptr;
    struct {uint32_t length; uint8_t data[kMessage];} ring[kRing];
    uint32_t ringHead = 0, ringCount = 0;
    volatile uint32_t channelUp = 0, channelChanged = 0, channelLost = 0;
    bool wasUp = false, published = false;
    uint32_t refreshes = 0;
    ShengBattmgr bm;
    ShengChargeAuth auth;
    bool chargeAuthEnabled = true;
    bool cableKnown = false, usbDisconnected = false;
    uint32_t cableGeneration = 0;
    IOTimerEventSource *authTimer = nullptr;
    uint32_t sdpLimit = 0;
    uint32_t nextChargeLogS = 0;
    uint32_t lastAdapterFamily = 0, lastUcsiStatus = 0;
    ShengAdspChannel *channel = nullptr;
    IOTimerEventSource *ucsiTimer = nullptr;
    uint8_t ucsiOut[kMessage];
    // Diagnosis (boot argument ucsi-delay, seconds): the first UCSI command (PPM_RESET) waits this long after the channel came up, so the
    // charger rows before it show what the port was doing without the reset.
    uint32_t ucsiDelayMs = 0;
    bool ucsiPending = false;
    uint8_t chargeLogBurst = 0;

    bool observeCable() {
        uint32_t generation = 0, status = 0;
        if (!qcom_ucsi_connection || !qcom_ucsi_connection(&generation, &status)) return false;
        const uint64_t now = chargeNowMs();
        if (!cableKnown || generation != cableGeneration) {
            cableKnown = true; cableGeneration = generation; usbDisconnected = false;
            sheng_charge_auth_reconnect(&auth, now);
            authTimer->cancelTimeout();
            sheng_battmgr_refresh(&bm, 1);
        }
        const int connected = ((status >> 19) & 1) && !usbDisconnected;
        const int pd_sink = ((status >> 16) & 7) == 3 && !((status >> 20) & 1);
        sheng_charge_auth_observe(&auth, connected, pd_sink ? 6 : 5, now);
        return true;
    }

    void ucsiSend(uint32_t n) {
        if (n) sheng_adsp_send(channel, ucsiOut, n);
        if (qcom_ucsi_polling && qcom_ucsi_polling()) ucsiTimer->setTimeoutMS(20);
    }
    static void ucsiTick(OSObject *owner, IOTimerEventSource *) {
        ShengBattery *self = OSDynamicCast(ShengBattery, owner);
        if (self && self->wasUp && self->ucsiPending) {
            self->ucsiPending = false;
            if (qcom_ucsi_start) self->ucsiSend(qcom_ucsi_start(self->ucsiOut));
            return;
        }
        if (self && self->wasUp && qcom_ucsi_tick) self->ucsiSend(qcom_ucsi_tick(self->ucsiOut));
    }

    static void dspState(void *context, int up) {
        ShengBattery *self = static_cast<ShengBattery *>(context);
        if (!up) {
            IOSimpleLockLock(self->ringLock);
            self->ringHead = self->ringCount = 0;
            IOSimpleLockUnlock(self->ringLock);
            __atomic_store_n(&self->channelLost, 1u, __ATOMIC_RELEASE);
        }
        __atomic_store_n(&self->channelUp, up ? 1u : 0u, __ATOMIC_RELEASE);
        __atomic_store_n(&self->channelChanged, 1u, __ATOMIC_RELEASE);
        self->inbox->interruptOccurred(nullptr, nullptr, 0);
    }
    static void dspReceive(void *context, const uint8_t *data, uint32_t length) {
        ShengBattery *self = static_cast<ShengBattery *>(context);
        IOSimpleLockLock(self->ringLock);
        if (self->ringCount < kRing && length <= kMessage) {
            auto &slot = self->ring[(self->ringHead + self->ringCount) % kRing];
            memcpy(slot.data, data, length);
            slot.length = length;
            self->ringCount++;
        } else {
            native_battery_stats[14] = native_battery_stats[14] + 1;
        }
        IOSimpleLockUnlock(self->ringLock);
        self->inbox->interruptOccurred(nullptr, nullptr, 0);
    }

    void pump() {
        if (!wasUp) return;
        if (auth.pending || bm.in_flight || bm.limit_in_flight || bm.keyboard_in_flight >= 0) return;
        sanitizeLimit();
        uint8_t out[SHENG_CHARGE_REQUEST_BYTES];
        uint32_t n = sheng_battmgr_next(&bm, out);
        if (!n) {
            if (auth.state == ChargeHostRole) {
                auth.host_ready = qcom_ucsi_data_host ? qcom_ucsi_data_host() : -95;
                if (!auth.host_ready && qcom_ucsi_request_data_host) ucsiSend(qcom_ucsi_request_data_host(ucsiOut));
            }
            n = sheng_charge_auth_next(&auth, chargeNowMs(), out);
        }
        if (!n) {
            const uint32_t delay = sheng_charge_auth_wait_ms(&auth, chargeNowMs());
            if (delay) authTimer->setTimeoutMS(delay);
            return;
        }
        if (sheng_adsp_send(channel, out, n)) native_battery_stats[15] = native_battery_stats[15] + 1;  // the timer skips the field
        request->setTimeoutMS(kRequestMs);
    }
    void number(const char *key, int64_t value) {
        const OSSymbol *symbol = OSSymbol::withCString(key);
        OSNumber *n = OSNumber::withNumber((unsigned long long)value, 32);
        if (symbol && n) setPSProperty(symbol, n);
        OSSafeReleaseNULL(n); OSSafeReleaseNULL(symbol);
    }
    void flag(const char *key, bool value) {
        const OSSymbol *symbol = OSSymbol::withCString(key);
        if (symbol) setPSProperty(symbol, value ? kOSBooleanTrue : kOSBooleanFalse);
        OSSafeReleaseNULL(symbol);
    }
    void recordRaw() {
        const int32_t priorOnline=native_charger_stats[0], priorAdapter=native_charger_stats[2], priorStatus=native_charger_stats[8];
        static const int fields[8] = {BmCapacity, BmGauge1Remaining, BmGauge1Full, BmGauge2Remaining, BmGauge2Full, BmTemperature, BmCurrent, -1};
        for (unsigned i = 0; i < 7; ++i) native_battery_raw[i] = (bm.valid >> fields[i]) & 1 ? bm.value[fields[i]] : -999999;
        native_battery_raw[7] = (int32_t)bm.valid;
        native_battery_raw[8] = bm.last_timeout;
        static const int charger[13] = {BmUsbOnline, BmUsbType, BmUsbAdapter, BmRealType, BmUsbLimit, BmUsbMax, BmUsbVoltage, BmUsbCurrent,
                                        BmStatus, BmChargeType, BmThermalLevel, BmChargeCurrent, BmPowerMax};
        static const int milli[13] = {0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 1, 0};
        if (qcom_dwc3_vbus && (bm.valid >> BmUsbOnline) & 1) qcom_dwc3_vbus(bm.value[BmUsbOnline]);
        for (unsigned i = 0; i < 13; ++i)
            native_charger_stats[i] = (bm.valid >> charger[i]) & 1 ? (milli[i] ? bm.value[charger[i]] / 1000 : bm.value[charger[i]]) : -1;
        static const int bits[4] = {BmAuthentic, BmSlaveAuthentic, BmPdVerified, BmInputSuspend};
        int32_t flags = 0;
        for (unsigned i = 0; i < 4; ++i)
            if ((bm.valid >> bits[i]) & 1) flags |= (bm.value[bits[i]] != 0) << i | 1 << (i + 8);
        native_charger_stats[13] = flags;
        native_charger_stats[14] = (int32_t)(bm.limit_sets | bm.limit_tries << 8 | (uint32_t)(bm.limit_port & 0xff) << 16);
        native_charger_stats[15] = bm.limit_result;
        // These GLINK replies are sequential, not a synchronous power sample.
        // valid is the battmgr reply bitmap. Never substitute ICL/max for Ibus.
        const bool edge=priorOnline!=native_charger_stats[0] ||
            (native_charger_stats[0]==1 && (priorAdapter!=native_charger_stats[2] || priorStatus!=native_charger_stats[8]));
        if (chargeLogDue(chargeNowMs(),edge))
            IOLog("[UniXNU-FIX][Charge] cycle=%u sync=0 valid=%x online=%d type=%d adapter=%d "
                  "vbus_uV=%d ibus_uA=%d icl_mA=%d max_mA=%d status=%d thermal=%d "
                  "soc_centi=%d temp_centi=%d discharge_uA=%d family=%x ucsi=%x lim=%x\n",
                  bm.cycles_done,bm.valid,native_charger_stats[0],native_charger_stats[1],
                  native_charger_stats[2],rawChargeField(BmUsbVoltage),rawChargeField(BmUsbCurrent),
                  native_charger_stats[4],native_charger_stats[5],native_charger_stats[8],
                  native_charger_stats[10],native_battery_raw[0],native_battery_raw[5],native_battery_raw[6],
                  lastAdapterFamily,lastUcsiStatus,unsigned(native_charger_stats[14]));
    }
    // 24A446 powerd reads ChargerData[NotChargingReason]. Its bit 0
    // denotes completion. Do not invent a hold or thermal policy for a
    // charger unable to keep up with the system load.
    bool liveChargeSample(const ShengBatterySnapshot &s) const {
        // All five are fast fields. At BmCycleDone each was answered or
        // invalidated by receive/timeout. charge_known alone includes cache.
        constexpr uint32_t needed=(1u<<BmPresent)|(1u<<BmUsbOnline)|
            (1u<<BmStatus)|(1u<<BmCurrent)|(1u<<BmCapacity);
        return (bm.valid & needed)==needed && s.charge_known && s.present &&
            s.external_known && s.status_known && s.external &&
            bm.value[BmPresent]==1 && bm.value[BmUsbOnline]==1 &&
            bm.value[BmCapacity]>=0 && bm.value[BmCapacity]<=10000 &&
            bm.value[BmCurrent]!=INT32_MIN && bm.value[BmCurrent]!=INT32_MAX;
    }
    int chargerReason(const ShengBatterySnapshot &s) const {
        if (!liveChargeSample(s)) return -1;
        if (s.fully_charged && bm.value[BmStatus]==4) return 1;
        // GLINK reports discharge-positive microamps. IOPMPowerSource
        // reports charge-positive milliamps. Require both representations.
        if (s.percent<100 && s.charging && s.current_ma>0 &&
            cai_gauge::charging(s.present,s.external,bm.value[BmStatus],bm.value[BmCurrent]))
            return 0;
        return -1;
    }
    static bool putDictU32(OSDictionary *d, const char *k, uint32_t v) {
        OSNumber *n=OSNumber::withNumber(v,32);
        const bool ok=n && d && d->setObject(k,n);
        OSSafeReleaseNULL(n);
        return ok;
    }
    void clearKey(const char *name) {
        // updateStatus copies the power-source dictionary into IORegistry.
        // An absent entry there alone cannot remove an already published key.
        if (properties && properties->getObject(name)) {
            properties->removeObject(name);
            removeProperty(name);
            settingsChangedSinceUpdate=true;
        }
    }
    void clearChargerData() { clearKey("ChargerData"); }
    void clearAdapterDetails() { clearKey("AdapterDetails"); }
    uint32_t ucsiStatusWord(bool &valid) const {
        uint32_t gen=0, st=0;
        valid=&qcom_ucsi_connection && qcom_ucsi_connection(&gen,&st);
        return valid ? st : 0u;
    }
    uint32_t resolveAdapterFamily(const ShengBatterySnapshot &s, bool ucsiValid, uint32_t ucsiSt) const {
        if (!s.external) return 0u;
        const bool ucsiConn=ucsiValid && ((ucsiSt>>19)&1u);
        const bool ucsiUsb=ucsiConn && ((ucsiSt>>21)&1u);
        const uint32_t pwr=(ucsiSt>>16)&7u;
        const uint32_t nonUsbFam=pwr==3u ? 0xe000400au : (pwr==4u || pwr==5u) ? 0xe0004009u : 0xe0004004u;
        if (s.adapter_family!=0xe0004007u)
            return (s.adapter_family==0xe0004000u && ucsiConn && !ucsiUsb) ? nonUsbFam : s.adapter_family;
        // Oplus SM8650 ADSP BC_USB_STATUS_GET prop 7 (USB_ADAP_TYPE):
        // 4/9=DCP, 10=APPLE_BRICK_ID, 17=OPLUS_CHG_USB_TYPE_PD_SDP.
        const int adap=((bm.valid>>BmUsbAdapter)&1u) ? bm.value[BmUsbAdapter] : 0;
        if (adap==4 || adap==9) return 0xe0004004u;
        if (adap==10) return 0xe0004008u;
        if (ucsiConn) {
            if (ucsiUsb && (ucsiSt>>29)==1u) return 0xe0004000u;
            if (!ucsiUsb) return nonUsbFam;
        }
        if (adap==17) {
            if (((bm.valid>>BmUsbType)&1u) && bm.value[BmUsbType]==1 && s.adapter_ma<=1500)
                return 0xe0004000u;
            return s.adapter_ma>=2500 ? 0xe0004009u : 0xe0004004u;
        }
        return s.adapter_family;
    }
    void setDictOrClear(const char *name, OSDictionary *d, bool ok) {
        const OSSymbol *key=ok ? OSSymbol::withCString(name) : nullptr;
        if (key && d) {
            setPSProperty(key,d);
            if (properties->getObject(key)!=d) clearKey(name);
        } else clearKey(name);
        OSSafeReleaseNULL(d);
        OSSafeReleaseNULL(key);
    }
    void publishAdapterDetails(const ShengBatterySnapshot &s, uint32_t familyCode) {
        if (!s.external) { clearAdapterDetails(); return; }
        OSDictionary *ad=OSDictionary::withCapacity(4);
        const bool ok=ad &&
            putDictU32(ad,"FamilyCode",familyCode) &&
            putDictU32(ad,"Watts",s.adapter_watts>0?uint32_t(s.adapter_watts):0u) &&
            putDictU32(ad,"AdapterVoltage",s.adapter_mv>0?uint32_t(s.adapter_mv):0u) &&
            putDictU32(ad,"Current",s.adapter_ma>0?uint32_t(s.adapter_ma):0u);
        setDictOrClear("AdapterDetails",ad,ok);
    }
    void sanitizeLimit() {
        if (!bm.limit_due) return;
        bool ucsiValid=false;
        const uint32_t st=ucsiStatusWord(ucsiValid);
        const bool nonUsb=ucsiValid && ((st>>19)&1u) && !((st>>21)&1u);
        const int adap=((bm.valid>>BmUsbAdapter)&1u) ? bm.value[BmUsbAdapter] : 0;
        if (!((bm.valid>>BmUsbOnline)&1u) || bm.value[BmUsbOnline]!=1 || adap>=9 || nonUsb)
            bm.limit_due=0;
    }
    void publishChargerData(const ShengBatterySnapshot &s) {
        const int reason=chargerReason(s);
        if (reason<0) { clearChargerData(); return; }
        OSDictionary *data=OSDictionary::withCapacity(1);
        OSNumber *mask=OSNumber::withNumber(static_cast<unsigned long long>(reason),64);
        const bool ok=data && mask && data->setObject("NotChargingReason",mask);
        OSSafeReleaseNULL(mask);
        setDictOrClear("ChargerData",data,ok);
    }
    void invalidateChargerData(bool lost=false) {
        if (!published) return;
        // Capacity and physical cable presence have independent lifetimes.
        // Withdraw only the two affirmative indications and their reason,
        // unless the entire PMIC GLINK channel went down (lost=true).
        setIsCharging(false);
        flag("FullyCharged",false);
        clearChargerData();
        if (lost) {
            setExternalConnected(false);
            setExternalChargeCapable(false);
            flag("AppleRawExternalConnected",false);
            clearAdapterDetails();
        }
        updateStatus();
    }
    bool chargeLogDue(uint64_t nowMs, bool changed) {
        // Same work loop as publish(). No new polling, timers, or requests.
        // Allow 1s edge cadence plus one immediate sub-second settlement/replug
        // burst so <5s fast replugs and post-plug BC1.2/PD settlement never drop.
        if (nextChargeLogS==UINT32_MAX) return false;
        const uint32_t now=uint32_t(nowMs/1000u);
        if (now+(changed?59u:0u)<nextChargeLogS) {
            if (!changed || chargeLogBurst>=1u) return false;
            ++chargeLogBurst;
            return true;
        }
        chargeLogBurst=0;
        nextChargeLogS=now+60u;
        return true;
    }
    int32_t rawChargeField(unsigned field) const {
        return ((bm.valid>>field)&1u) ? bm.value[field] : INT32_MIN;
    }
    void publish() {
        ShengBatterySnapshot s;
        sheng_battmgr_snapshot(&bm, &s);
        if (((bm.valid>>BmUsbOnline)&1u) && bm.value[BmUsbOnline]!=1) s.external=0;
        bool ucsiValid=false;
        lastUcsiStatus=ucsiStatusWord(ucsiValid);
        lastAdapterFamily=resolveAdapterFamily(s,ucsiValid,lastUcsiStatus);
        // A GLINK timeout must not overwrite the last published capacity with zero.
        if (!s.charge_known) {
            invalidateChargerData();
            if (bm.cycles_done <= 3) IOLog("caihong-batt: invalid capacity valid=%x\n", (unsigned)bm.valid);
            recordRaw();
            return;
        }
        const bool validLimit=(bm.valid>>BmUsbLimit)&1;
        const bool live=liveChargeSample(s);
        s.charging=live && s.percent<100 && s.current_ma>0 &&
            cai_gauge::charging(s.present,s.external,bm.value[BmStatus],bm.value[BmCurrent]);
        s.fully_charged=live && bm.value[BmStatus]==4;
        setBatteryInstalled(s.present);
        if (s.external_known) {
            setExternalConnected(s.external);
            setExternalChargeCapable(s.external && (!validLimit || bm.value[BmUsbLimit]>0));
            // macOS powerd reads AppleRawExternalConnected to decide whether displayed capacity may rise while charging.
            flag("AppleRawExternalConnected", s.external);
        }
        if (s.external_known && s.status_known) setIsCharging(s.charging);
        setAtCriticalLevel(s.critical);
        setCurrentCapacity((unsigned)s.percent);
        setMaxCapacity(100);
        setVoltage((unsigned)(s.voltage_mv > 0 ? s.voltage_mv : 0));
        setAmperage(s.current_ma);
        if (s.cycles > 0) setCycleCount((unsigned)s.cycles);
        setTimeRemaining(s.charging ? (s.time_to_full_min >= 0 ? s.time_to_full_min : 0xffff)
                                    : (s.time_to_empty_min >= 0 ? s.time_to_empty_min : 0xffff));
        if (s.external_known && s.status_known) flag("FullyCharged", s.fully_charged);
        number("InstantAmperage", s.current_ma);
        if (s.temperature_valid) number("Temperature", cai_gauge::deciKelvin(s.temperature));
        if (s.raw_mah > 0) number("AppleRawCurrentCapacity", s.raw_mah);
        if (s.full_mah > 0) {number("AppleRawMaxCapacity", s.full_mah); number("NominalChargeCapacity", s.full_mah);}
        if (s.design_mah > 0) number("DesignCapacity", s.design_mah);
        if (OSDictionary *bd = OSDictionary::withCapacity(8)) {
            auto putU32 = [&](const char *k, uint32_t val) { putDictU32(bd, k, val); };
            const unsigned fullCap=s.full_mah>0?unsigned(s.full_mah):0;
            const unsigned designCap=s.design_mah>0?unsigned(s.design_mah):0;
            if (s.cycles>0) putU32("CycleCount",unsigned(s.cycles));
            if (designCap) putU32("DesignCapacity", designCap);
            if (fullCap) {
                putU32("AppleRawMaxCapacity", fullCap);
                putU32("NominalChargeCapacity", fullCap);
            }
            if (s.raw_mah>0) putU32("RemainingCapacity",unsigned(s.raw_mah));
            if (s.voltage_mv>0) putU32("Voltage",unsigned(s.voltage_mv));
            if (OSString *bs = OSString::withCString("OPD2404BATT000001")) {
                bd->setObject("Serial", bs);
                bs->release();
            }
            const OSSymbol *bdKey = OSSymbol::withCString("BatteryData");
            if (bdKey) { setPSProperty(bdKey, bd); bdKey->release(); }
            bd->release();
        }
        if (OSString *topSerial = OSString::withCString("OPD2404BATT000001")) {
            if (const OSSymbol *sKey = OSSymbol::withCString("Serial")) {
                setPSProperty(sKey, topSerial);
                sKey->release();
            }
            topSerial->release();
        }
        number("NotChargingReason", 0);
        publishChargerData(s);
        if (s.design_mah>0 && s.full_mah>0)
            number("MaximumCapacityPercent",cai_gauge::health(unsigned(s.full_mah),unsigned(s.design_mah)));
        // v518: Must stay 1 (powerd skips calloc(packCount, 0xc0) when 0 and crashes at [packs+0x6c]).
        number("BatteryPackCount",1);
        if (bm.cycles_done<=3 || bm.cycles_done%60u==0u)
            IOLog("cai-gauge: soc=%d mv=%d ma=%d temp_centi=%d online=%u charge=%u valid=%x\n",
                s.percent,s.voltage_mv,s.current_ma,s.temperature_valid?s.temperature:-9999,
                unsigned(s.external),unsigned(s.charging),unsigned(bm.valid));
        publishAdapterDetails(s, lastAdapterFamily);
        native_battery_stats[1] = s.percent; native_battery_stats[2] = s.voltage_mv; native_battery_stats[3] = s.current_ma;
        native_battery_stats[4] = s.temperature;
        native_battery_stats[5] = s.present | s.external << 1 | s.charging << 2 | s.fully_charged << 3 | bm.enabled << 4;
        native_battery_stats[10] = (bm.valid >> BmUsbType) & 1 ? bm.value[BmUsbType] : -1;
        native_battery_stats[11] = s.full_mah; native_battery_stats[12] = s.design_mah; native_battery_stats[13] = s.cycles;
        recordRaw();
        if (!published) {
            IOLog("caihong-batt: capacity=%d voltage=%d mV\n", s.percent, s.voltage_mv);
            // The properties are in place before anyone finds the service.
            published = true;
            registerService();
            native_battery_stats[0] = 4;
        }
        updateStatus();
    }
    void counters() {
        native_battery_stats[6] = (int32_t)bm.cycles_done;
        native_battery_stats[7] = (int32_t)bm.responses;
        native_battery_stats[8] = (int32_t)(bm.timeouts | bm.errors << 16);
        native_battery_stats[9] = (int32_t)bm.notifications;
        native_battery_stats[14] = (native_battery_stats[14] & 0xffff) | (int32_t)(bm.ignored << 16);
        native_charger_auth_stats[0] = (int32_t)auth.state;
        native_charger_auth_stats[1] = (int32_t)auth.generation;
        native_charger_auth_stats[2] = auth.result; native_charger_auth_stats[3] = auth.last_result;
        native_charger_auth_stats[4] = (int32_t)auth.gauge_verified; native_charger_auth_stats[5] = (int32_t)auth.adapter_verified;
        native_charger_auth_stats[6] = auth.pending ? (int32_t)(auth.opcode | auth.property << 8) : 0;
        native_charger_auth_stats[7] = (int32_t)auth.reads; native_charger_auth_stats[8] = (int32_t)auth.writes;
        native_charger_auth_stats[9] = (int32_t)auth.errors; native_charger_auth_stats[10] = (int32_t)auth.timeouts;
        native_charger_auth_stats[11] = (int32_t)auth.retries; native_charger_auth_stats[12] = auth.host_ready;
        native_charger_auth_stats[13] = (int32_t)auth.diagnostic_valid;
        for (unsigned i = 0; i < ChargeDiagnosticCount; ++i)
            native_charger_auth_stats[14+i] = (auth.diagnostic_valid >> i) & 1 ? auth.diagnostic[i] : -1;
    }
    void handle(int result) {
        if (result == BmCycleDone) {
            publish();
            if (!observeCable() && (bm.valid >> BmUsbOnline) & 1) {
                int type = (bm.valid >> BmUsbAdapter) & 1 ? bm.value[BmUsbAdapter] : 0;
                if (!type && (bm.valid >> BmUsbType) & 1) type = bm.value[BmUsbType];
                if (type < 6 && (bm.valid >> BmRealType) & 1 && bm.value[BmRealType] >= 6 && bm.value[BmRealType] <= 8)
                    type = bm.value[BmRealType];
                sheng_charge_auth_observe(&auth, bm.value[BmUsbOnline], type, chargeNowMs());
            }
        }
        pump();
        counters();
    }

    void sendEnable() {
        uint8_t enable[SHENG_BATTMGR_ENABLE_BYTES];
        sheng_adsp_send(channel, enable, sheng_battmgr_enable_request(enable));
    }
    void resetChannelState() {
        request->cancelTimeout();
        authTimer->cancelTimeout();
        ucsiTimer->cancelTimeout();
        refresh->cancelTimeout();
        ucsiPending = false;
        qcom_ucsi_down();
        invalidateChargerData(true);
        sheng_battmgr_init(&bm);
        bm.sdp_limit_ua = sdpLimit;
        sheng_charge_auth_init(&auth, chargeAuthEnabled ? &kChargeCrypto : nullptr);
        cableKnown = usbDisconnected = false;
        lastAdapterFamily = lastUcsiStatus = 0;
    }
    static void inboxAction(OSObject *owner, IOInterruptEventSource *, int) {
        ShengBattery *self = OSDynamicCast(ShengBattery, owner);
        if (!self || !self->channel) return;
        if (__atomic_exchange_n(&self->channelChanged, 0u, __ATOMIC_ACQ_REL)) {
            const bool up = __atomic_load_n(&self->channelUp, __ATOMIC_ACQUIRE) != 0;
            // A down/up pair may coalesce into one event. Remember the loss so the latest cover state is always replayed.
            if (__atomic_exchange_n(&self->channelLost, 0u, __ATOMIC_ACQ_REL)) {
                self->resetChannelState();
                self->wasUp = false;
            }
            const bool before = self->wasUp;
            self->wasUp = up;
            if (up && !before) {
                const int attached = __atomic_load_n(&gKeyboardAttached, __ATOMIC_ACQUIRE);
                if (attached >= 0) sheng_battmgr_keyboard(&self->bm, attached);
                native_battery_stats[0] = self->published ? 4 : 3;
                self->sendEnable();
                if (qcom_ucsi_start && self->ucsiDelayMs) {self->ucsiPending = true; self->ucsiTimer->setTimeoutMS(self->ucsiDelayMs);}
                else if (qcom_ucsi_start) self->ucsiSend(qcom_ucsi_start(self->ucsiOut));
                sheng_battmgr_refresh(&self->bm, 1);
                self->pump();
                self->refresh->setTimeoutMS(kRefreshMs);
            }
            if (!up && before) self->resetChannelState();
        }
        const int attached = __atomic_load_n(&gKeyboardAttached, __ATOMIC_ACQUIRE);
        if (self->wasUp && attached >= 0) {
            sheng_battmgr_keyboard(&self->bm, attached);
            self->pump();
        }
        for (;;) {
            uint8_t data[kMessage];
            uint32_t length = 0;
            IOSimpleLockLock(self->ringLock);
            if (self->ringCount) {
                auto &slot = self->ring[self->ringHead];
                length = slot.length;
                memcpy(data, slot.data, length);
                self->ringHead = (self->ringHead + 1) % kRing;
                self->ringCount--;
            }
            IOSimpleLockUnlock(self->ringLock);
            if (!length) break;
            if (qcom_ucsi_receive && length >= 4 && (data[0] | data[1] << 8 | data[2] << 16 | (uint32_t)data[3] << 24) == 32779u) {
                self->ucsiSend(qcom_ucsi_receive(data, length, self->ucsiOut));
                self->observeCable();
                self->pump();
                continue;
            }
            if (sheng_charge_auth_receive(&self->auth, data, length, chargeNowMs())) {
                self->request->cancelTimeout();
                if (self->auth.state == ChargeDiagnostics && !self->auth.diagnostic_cursor)
                    sheng_battmgr_refresh(&self->bm, 1);
                self->handle(BmAnswer);
                continue;
            }
            const bool onlineReply = self->bm.in_flight && self->bm.cursor == BmUsbOnline;
            const int result = sheng_battmgr_receive(&self->bm, data, length);
            if (onlineReply && (result == BmAnswer || result == BmCycleDone) && (self->bm.valid >> BmUsbOnline) & 1) {
                self->usbDisconnected = self->bm.value[BmUsbOnline] == 0;
                if (self->usbDisconnected) {
                    sheng_charge_auth_observe(&self->auth, 0, 0, chargeNowMs());
                    self->authTimer->cancelTimeout();
                }
            }
            if (result == BmAnswer || result == BmCycleDone) self->request->cancelTimeout();
            self->handle(result);
        }
    }
    static void requestAction(OSObject *owner, IOTimerEventSource *) {
        ShengBattery *self = OSDynamicCast(ShengBattery, owner);
        if (!self || !self->wasUp) return;
        if (self->auth.pending) {
            sheng_charge_auth_timeout(&self->auth, chargeNowMs()); self->handle(BmAnswer); return;
        }
        const uint32_t before = self->bm.cycles_done;
        sheng_battmgr_timeout(&self->bm);
        self->handle(self->bm.cycles_done != before ? BmCycleDone : BmAnswer);
    }
    static void refreshAction(OSObject *owner, IOTimerEventSource *sender) {
        ShengBattery *self = OSDynamicCast(ShengBattery, owner);
        if (!self || !self->wasUp) return;
        if (!self->bm.enabled) self->sendEnable();
        sheng_battmgr_refresh(&self->bm, ++self->refreshes % kSlowEvery == 0);
        self->handle(BmAnswer);
        sender->setTimeoutMS(kRefreshMs);
    }
    static void authAction(OSObject *owner, IOTimerEventSource *) {
        ShengBattery *self = OSDynamicCast(ShengBattery, owner);
        if (self && self->wasUp) self->handle(BmAnswer);
    }

public:
    bool startBattery() {
        sheng_battmgr_init(&bm);
        uint32_t authentication = 1;
        PE_parse_boot_argn("charge-auth", &authentication, sizeof authentication);
        chargeAuthEnabled = authentication != 0;
        sheng_charge_auth_init(&auth, chargeAuthEnabled ? &kChargeCrypto : nullptr);
        uint32_t ma = 0;
        if (PE_parse_boot_argn("usb-sdp-ma", &ma, sizeof ma)) bm.sdp_limit_ua = ma > 3000 ? 3000000u : ma * 1000u;
        sdpLimit = bm.sdp_limit_ua;
        uint32_t chargeLog = 1;
        PE_parse_boot_argn("unixnu-fix-log", &chargeLog, sizeof chargeLog);
        if (!chargeLog) nextChargeLogS=UINT32_MAX;
        uint32_t delay = 0;
        if (PE_parse_boot_argn("ucsi-delay", &delay, sizeof delay)) ucsiDelayMs = delay > 600 ? 600000u : delay * 1000u;
        loop = IOWorkLoop::workLoop();
        ringLock = IOSimpleLockAlloc();
        inbox = IOInterruptEventSource::interruptEventSource(this, &ShengBattery::inboxAction);
        request = IOTimerEventSource::timerEventSource(this, &ShengBattery::requestAction);
        refresh = IOTimerEventSource::timerEventSource(this, &ShengBattery::refreshAction);
        ucsiTimer = IOTimerEventSource::timerEventSource(this, &ShengBattery::ucsiTick);
        authTimer = IOTimerEventSource::timerEventSource(this, &ShengBattery::authAction);
        if (!loop || !ringLock || !inbox || !request || !refresh || !ucsiTimer || !authTimer || loop->addEventSource(inbox) != kIOReturnSuccess ||
            loop->addEventSource(request) != kIOReturnSuccess || loop->addEventSource(refresh) != kIOReturnSuccess ||
            loop->addEventSource(ucsiTimer) != kIOReturnSuccess || loop->addEventSource(authTimer) != kIOReturnSuccess)
            return false;
        native_battery_stats[0] = 1;
        const ShengAdspClient client = {&ShengBattery::dspState, &ShengBattery::dspReceive};
        channel = sheng_adsp_channel ? sheng_adsp_channel("PMIC_RTR_ADSP_APPS", 1024, 4, 0, &client, this) : nullptr;
        if (!channel) return false;
        native_battery_stats[0] = 2;
        __atomic_store_n(&gKeyboardInbox, inbox, __ATOMIC_RELEASE);
        inbox->interruptOccurred(nullptr, nullptr, 0);  // replay a cover state received before this service started
        return true;
    }
};
OSDefineMetaClassAndStructors(ShengBattery, IOPMPowerSource)

// Called by BatteryProbe.cpp once this file's classes are registered.
extern "C" void sheng_battery_start(void) {
    ShengBattery *battery = OSTypeAlloc(ShengBattery);
    if (!battery || !battery->init() || !battery->attach(IOService::getPlatform())) {
        if (battery) battery->release();
        native_battery_stats[0] = -1;
        return;
    }
    if (!battery->startBattery()) {
        native_battery_stats[0] = native_battery_stats[0] > 0 ? -native_battery_stats[0] - 1 : -1;
        battery->detach(IOService::getPlatform());
        battery->release();
        return;
    }
    battery->release();  // the platform's attachment keeps it
}

// Nonblocking handoff; PMIC requests stay on the battery work loop and share its one-request queue.
extern "C" void sheng_battery_keyboard_attached(int attached) {
    __atomic_store_n(&gKeyboardAttached, attached ? 1 : 0, __ATOMIC_RELEASE);
    IOInterruptEventSource *event = __atomic_load_n(&gKeyboardInbox, __ATOMIC_ACQUIRE);
    if (event) event->interruptOccurred(nullptr, nullptr, 0);
}
