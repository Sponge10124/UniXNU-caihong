// SPDX-License-Identifier: BSD-2-Clause-Patent
// OPD2404 CoreAudio HAL AudioServerPlugIn:
//   - 2 / 12: 24A446 J820AP speaker and mic graphs, stereo hardware rings at 48 kHz.
//   - Device 6 ("DisplayPort Audio" / EDID monitor name): dynamic stereo 48 kHz DisplayPort external audio output
//   - Device 9 ("External Headphones"): dynamic stereo 48 kHz USB-C analog headset (WCD939x RX + WCD-USBSS) output
#include <CoreAudio/AudioServerPlugIn.h>
#include <TargetConditionals.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#if __has_feature(ptrauth_calls)
#include <ptrauth.h>
#endif
#include <IOKit/IOKitLib.h>
#include <mach/mach_time.h>
#include <mach/mach.h>
#include <mach/thread_policy.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <sys/mman.h>
#include <math.h>
#include <stddef.h>
#include <pthread.h>
#include <stdatomic.h>
#include <string.h>
#include <unistd.h>
#include <os/log.h>
#include "PadAudioAbi.h"
// The first 160 bytes and the extensions at 1024+ retain their existing ABI.
// A forward correction skips at least 3 * 480 + 1 timestamps. At most 47
// such gaps can intersect a 65536-frame ring, including its two edges.
enum { OPD_GAP_OFFSET = 160, OPD_GAP_SLOTS = 48 };
typedef struct { uint64_t begin, end; } OpdGap;
typedef struct {
    uint32_t seq, count, oldest, reserved;
    uint64_t first, writingThrough;
    OpdGap gap[OPD_GAP_SLOTS];
} OpdCapture;
typedef char OpdControlSizeCheck[sizeof(ShengAudioControl) <= OPD_GAP_OFFSET ? 1 : -1];
typedef char OpdGapSizeCheck[OPD_GAP_OFFSET + sizeof(OpdCapture) <= PAD_AUDIO_DP_OFFSET ? 1 : -1];
typedef char OpdGapCountCheck[(OPD_GAP_SLOTS-2)*(3u*SHENG_AUDIO_PERIOD_FRAMES+1u)
                             >= SHENG_AUDIO_RING_FRAMES ? 1 : -1];
static inline OpdCapture *opdCapture(ShengAudioControl *control) {
    return (OpdCapture *)((uint8_t *)control + OPD_GAP_OFFSET);
}
static inline uint64_t opdOldest(const OpdCapture *m, uint64_t written) {
    const uint64_t reservation = __atomic_load_n(&m->writingThrough, __ATOMIC_ACQUIRE);
    const uint64_t limit = reservation > written ? reservation : written;
    return limit > SHENG_AUDIO_RING_FRAMES ? limit - SHENG_AUDIO_RING_FRAMES : 0;
}


enum {
    kPlugIn = kAudioObjectPlugInObject,
    kDevice = 2,
    kOutStream = 3,
    kInStream = 4,
    kVolume = 5,
    kDpDevice = 6,
    kDpOutStream = 7,
    kDpVolume = 8,
    kHphDevice = 9,
    kHphOutStream = 10,
    kHphVolume = 11,
    kMicDevice = 12,
    kMute = 13,
    kDpMute = 14,
    kHphMute = 15,
    kMicSource = 16,
    kMaxObject = kMicSource,
};

#define kDeviceUID "Speaker"
#define kModelUID "Speaker"
#define kMicDeviceUID "Digital Mic"
#define kMicModelUID "Digital Mic"
#define kDpDeviceUID "OPD2404DisplayPortAudio"
#define kDpModelUID "OPD2404DisplayPortModel"
#define kHphDeviceUID "OPD2404ExternalHeadphones"
#define kHphModelUID "OPD2404ExternalHeadphonesModel"
static const Float64 kRate = SHENG_AUDIO_RATE;
static const UInt32 kZeroPeriod = PAD_AUDIO_ZTS_PERIOD_FRAMES;

static uint64_t gZeroSeed, gDpZeroSeed, gHphZeroSeed;
static uint64_t gLocalAnchor[PadAudioClkCount];
static _Atomic uint64_t gMicLocalAnchor;
// Wait for a full capture period plus one for completion scheduling.
// Use the original sample time, generation and ring validity checks.
static _Atomic uint64_t r3Early,r3Stale,r3Valid,r3Invalid,r4GapFrames;
#define R3_MIC_SAFE (2u * SHENG_AUDIO_PERIOD_FRAMES)

static AudioServerPlugInHostRef gHost;
static pthread_mutex_t gLock = PTHREAD_MUTEX_INITIALIZER;
static atomic_uint gRefs = 1;
static io_connect_t gConnect;
static ShengAudioControl *gControl;
static PadAudioDpState *gDpCtl;
static PadAudioHphState *gHphCtl;
static PadAudioClockEntry *gClk;
static int16_t *gOut, *gIn, *gDpOut, *gHphOut;
static UInt32 gIoUsers, gMicIoUsers, gDpIoUsers, gHphIoUsers;
static _Atomic Float32 gVolume = 0.75f;
static _Atomic Float32 gDpVolume = 1.0f;
static _Atomic Float32 gHphVolume = 0.75f;
static _Atomic UInt32 gMuted = 0;
static _Atomic UInt32 gDpMuted = 0;
static _Atomic UInt32 gHphMuted = 0;
static Float64 gHostTicksPerFrame;
static atomic_int gDpAdvertised = 0;
static atomic_int gHphAdvertised = 0;
static atomic_uint gDpLastNameSeq = 0;
static int gWatchStarted = 0;

// 24A446 reports four built-in microphones. Retain the v515 stereo speaker VAD.
// OPD2404 shared rings are always two channels, including during route changes.
enum { kMicChannels = 4, kSpeakerChannels = 2 };
static UInt32 streamWidth(AudioObjectID id) {
    if (id == kInStream || id == kMicDevice) return kMicChannels;
    return (id == kDevice || id == kOutStream) ? kSpeakerChannels : 2;
}
static const UInt32 kSources[] = {'imic', 'smic', 'fmic', 'lmic'};
static pthread_mutex_t gSourceLock = PTHREAD_MUTEX_INITIALIZER;
static UInt32 gSources[kMicChannels] = {'imic', 'smic', 'fmic', 'lmic'};
static UInt32 gSourceCount = kMicChannels;
// Two bits per logical mic, always take a coherent snapshot per IO buffer.
static _Atomic UInt32 gMicMap = 0x44u;
static int micScope(AudioObjectID id, const AudioObjectPropertyAddress *a) {
    return id == kMicDevice && a->mScope == kAudioObjectPropertyScopeInput &&
           a->mElement == kAudioObjectPropertyElementMain;
}
// HAL derives the device data-source property from a selector control.
// Keep both entry points on one map. The control has global properties
// and declares the device input/main scope through its own metadata.
static int micSelector(AudioObjectID o, const AudioObjectPropertyAddress *a) {
    return o == kMicSource && a->mScope == kAudioObjectPropertyScopeGlobal &&
           a->mElement == kAudioObjectPropertyElementMain;
}
static int writesSources(AudioObjectID o, const AudioObjectPropertyAddress *a) {
    return (micSelector(o,a) && a->mSelector == kAudioSelectorControlPropertyCurrentItem) ||
           (micScope(o,a) && a->mSelector == 'ssrc');
}
// A qualified owned-objects query requests only the given classes and
// their subclasses. A stream returned before the selector is not a control.
static int micClassMatches(AudioObjectID child, const void *q, UInt32 qs) {
    for (UInt32 i=0; i<qs; i+=sizeof(AudioClassID)) {
        AudioClassID klass;
        memcpy(&klass,(const UInt8 *)q+i,sizeof klass);
        if (klass == kAudioObjectClassID ||
            (child == kInStream && klass == kAudioStreamClassID) ||
            (child == kMicSource && (klass == kAudioControlClassID ||
             klass == kAudioSelectorControlClassID || klass == kAudioDataSourceControlClassID)))
            return 1;
    }
    return 0;
}
static OSStatus setSources(const void *data, UInt32 size) {
    if (!data || !size || size > sizeof(gSources) || size % sizeof(UInt32))
        return kAudioHardwareBadPropertySizeError;
    UInt32 selected[kMicChannels], n = size / sizeof(UInt32), bits = 0;
    memcpy(selected, data, size);
    for (UInt32 i=0; i<n; ++i) {
        unsigned j=0;
        while (j<kMicChannels && kSources[j]!=selected[i]) ++j;
        if (j==kMicChannels) return kAudioHardwareIllegalOperationError;
        bits |= (j & 1u) << (2*i);
    }
    // If a route selects only one or two positions, repeat that selection.
    for (UInt32 i=n; i<kMicChannels; ++i)
        bits |= ((bits >> (2*(i%n))) & 1u) << (2*i);
    pthread_mutex_lock(&gSourceLock);
    int changed = gSourceCount != n || memcmp(selected, gSources, size);
    if (changed) {
        memcpy(gSources, selected, size);
        gSourceCount = n;
        atomic_store(&gMicMap, bits);
    }
    pthread_mutex_unlock(&gSourceLock);
    if (changed) os_log(OS_LOG_DEFAULT, "opd-mic-source: selected=%u", (unsigned)n);
    if (changed && gHost) {
        AudioObjectPropertyAddress a = {'ssrc',kAudioObjectPropertyScopeInput,kAudioObjectPropertyElementMain};
        AudioObjectPropertyAddress c = {kAudioSelectorControlPropertyCurrentItem,
            kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
        gHost->PropertiesChanged(gHost, kMicSource, 1, &c);
        gHost->PropertiesChanged(gHost, kMicDevice, 1, &a);
    }
    return 0;
}

static int mapType(uint32_t type, void **out) {
    mach_vm_address_t address = 0;
    mach_vm_size_t size = 0;
    if (IOConnectMapMemory64(gConnect, type, mach_task_self(), &address, &size, kIOMapAnywhere) != kIOReturnSuccess) return -1;
    *out = (void *)(uintptr_t)address;
    return 0;
}

static int connectService(void) {
    if (gControl) return 0;
    io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching(SHENG_AUDIO_CLASS));
    if (!service) return -1;
    kern_return_t kr = IOServiceOpen(service, mach_task_self(), 0, &gConnect);
    IOObjectRelease(service);
    if (kr != KERN_SUCCESS) return -1;
    void *control = NULL, *out = NULL, *in = NULL, *dpOut = NULL, *hphOut = NULL;
    if (mapType(ShengAudioMemoryControl, &control) ||
        mapType(ShengAudioMemoryOutput, &out) ||
        mapType(ShengAudioMemoryInput, &in)) {
        IOServiceClose(gConnect);
        gConnect = 0;
        return -1;
    }
    ShengAudioControl *c = control;
    if (c->magic != SHENG_AUDIO_MAGIC || c->version != SHENG_AUDIO_VERSION ||
        c->in_channels != 2 || c->out_channels != 2 || c->ring_frames != SHENG_AUDIO_RING_FRAMES) {
        IOServiceClose(gConnect);
        gConnect = 0;
        return -1;
    }
    if (mapType(PadAudioMemoryDpOutput, &dpOut) == 0) {
        gDpOut = dpOut;
    }
    if (mapType(PadAudioMemoryHphOutput, &hphOut) == 0) {
        gHphOut = hphOut;
    }
    gOut = out;
    gIn = in;
    gControl = c;
    gDpCtl = (PadAudioDpState *)((uint8_t *)c + PAD_AUDIO_DP_OFFSET);
    gHphCtl = (PadAudioHphState *)((uint8_t *)c + PAD_AUDIO_HPH_OFFSET);
    gClk = (PadAudioClockEntry *)((uint8_t *)c + PAD_AUDIO_CLK_OFFSET);
    gHostTicksPerFrame = (Float64)c->ticks_per_frame_q32 / 4294967296.0;
    atomic_store(&gDpAdvertised, (gDpOut && (c->state & PadAudioDpAvailable)) ? 1 : 0);
    atomic_store(&gHphAdvertised, (gHphOut && (c->state & PadAudioHphAvailable)) ? 1 : 0);
    atomic_store(&gDpLastNameSeq, gDpCtl->dp_name_seq);
    ShengAudioDiag *diag = (ShengAudioDiag *)((uint8_t *)gControl + SHENG_AUDIO_DIAG_OFFSET);
    diag->host_clock_result = -2;
    return 0;
}

static kern_return_t call(uint32_t selector) {
    return gConnect ? IOConnectCallScalarMethod(gConnect, selector, NULL, 0, NULL, NULL) : KERN_FAILURE;
}

static int dpAvailable(void) {
    return atomic_load(&gDpAdvertised) != 0;
}

static int hphAvailable(void) {
    return atomic_load(&gHphAdvertised) != 0;
}

static void *dpWatchThread(void *arg) {
    (void)arg;
    for (;;) {
        usleep(500000);
        pthread_mutex_lock(&gLock);
        if (!gControl) (void)connectService();
        const int nowAvail = (gControl && gDpOut && (gControl->state & PadAudioDpAvailable)) ? 1 : 0;
        const int nowHph = (gControl && gHphOut && (gControl->state & PadAudioHphAvailable)) ? 1 : 0;
        const uint32_t seq = gDpCtl ? gDpCtl->dp_name_seq : 0;
        const int prevAvail = atomic_exchange(&gDpAdvertised, nowAvail);
        const int prevHph = atomic_exchange(&gHphAdvertised, nowHph);
        const uint32_t prevSeq = atomic_exchange(&gDpLastNameSeq, seq);
        AudioServerPlugInHostRef host = gHost;
        pthread_mutex_unlock(&gLock);
        if (host && (nowAvail != prevAvail || nowHph != prevHph)) {
            AudioObjectPropertyAddress changed[2] = {
                {kAudioPlugInPropertyDeviceList, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain},
                {kAudioObjectPropertyOwnedObjects, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain},
            };
            host->PropertiesChanged(host, kPlugIn, 2, changed);
        } else if (host && nowAvail && seq != prevSeq) {
            AudioObjectPropertyAddress changed[1] = {
                {kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain},
            };
            host->PropertiesChanged(host, kDpDevice, 1, changed);
        }
    }
    return NULL;
}

static AudioStreamBasicDescription format(UInt32 channels) {
    AudioStreamBasicDescription f = {0};
    f.mSampleRate = kRate;
    f.mFormatID = kAudioFormatLinearPCM;
    f.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagsNativeEndian | kAudioFormatFlagIsPacked;
    f.mBytesPerPacket = 4 * channels;
    f.mFramesPerPacket = 1;
    f.mBytesPerFrame = 4 * channels;
    f.mChannelsPerFrame = channels;
    f.mBitsPerChannel = 32;
    return f;
}

#define REPLY(type, value) do { if (inDataSize < sizeof(type)) return kAudioHardwareBadPropertySizeError; *(type *)outData = (value); *outDataSize = sizeof(type); return 0; } while (0)
#define REPLY_STR(text) REPLY(CFStringRef, CFSTR(text))
static UInt32 latencyFrames(AudioObjectPropertyScope scope) {
    if (scope == kAudioObjectPropertyScopeInput) {
        return 2u * SHENG_AUDIO_PERIOD_FRAMES;
    }
    return PAD_AUDIO_OUT_LATENCY_FRAMES;
}

static HRESULT QueryInterface(void *self, REFIID uuid, LPVOID *out);
static ULONG AddRef(void *self) { (void)self; return atomic_fetch_add(&gRefs, 1) + 1; }
static ULONG Release(void *self) { (void)self; UInt32 r = atomic_load(&gRefs); if (r) r = atomic_fetch_sub(&gRefs, 1) - 1; return r; }

static void keepImageResident(void) {
    Dl_info info;
    if (!dladdr((const void *)&keepImageResident, &info) || !info.dli_fbase) return;
    const struct mach_header_64 *header = info.dli_fbase;
    if (header->magic != MH_MAGIC_64) return;
    intptr_t slide = 0;
    const struct load_command *command = (const struct load_command *)(header + 1);
    const struct load_command *first = command;
    for (uint32_t i = 0; i < header->ncmds; ++i, command = (const struct load_command *)((const uint8_t *)command + command->cmdsize)) {
        const struct segment_command_64 *segment = (const struct segment_command_64 *)command;
        if (command->cmd == LC_SEGMENT_64 && !strcmp(segment->segname, "__TEXT")) slide = (intptr_t)header - (intptr_t)segment->vmaddr;
    }
    command = first;
    for (uint32_t i = 0; i < header->ncmds; ++i, command = (const struct load_command *)((const uint8_t *)command + command->cmdsize)) {
        const struct segment_command_64 *segment = (const struct segment_command_64 *)command;
        if (command->cmd != LC_SEGMENT_64 || !segment->vmsize || !strcmp(segment->segname, "__LINKEDIT")) continue;
        (void)mlock((const void *)(uintptr_t)(segment->vmaddr + (uint64_t)slide), (size_t)segment->vmsize);
    }
}

static void opdInitOnce(void);
static OSStatus Initialize(AudioServerPlugInDriverRef d, AudioServerPlugInHostRef host) {
    keepImageResident();
    static pthread_once_t initialize = PTHREAD_ONCE_INIT;
    pthread_once(&initialize, opdInitOnce);
    (void)d;
    gHost = host;
    pthread_mutex_lock(&gLock);
    const int connected = connectService();
    if (!gWatchStarted) {
        pthread_t th;
        if (pthread_create(&th, NULL, dpWatchThread, NULL) == 0) {
            pthread_detach(th);
            gWatchStarted = 1;
        }
    }
    pthread_mutex_unlock(&gLock);
    os_log_error(OS_LOG_DEFAULT, "OPD2404Audio: loaded, service %{public}s (dp=%d)",
                 connected ? "not connected" : "connected", dpAvailable());
    if (gControl) {
        ShengAudioDiag *diag = (ShengAudioDiag *)((uint8_t *)gControl + SHENG_AUDIO_DIAG_OFFSET);
        diag->loads += 1;
        diag->volume_milli = (UInt32)(gVolume * 1000.0f);
        if (gDpCtl) gDpCtl->dp_volume_milli = (UInt32)(gDpVolume * 1000.0f);
        if (gHphCtl) gHphCtl->hph_volume_milli = (UInt32)(gHphVolume * 1000.0f);
    }
    return 0;
}

static OSStatus CreateDevice(AudioServerPlugInDriverRef d, CFDictionaryRef desc, const AudioServerPlugInClientInfo *c, AudioObjectID *o) { (void)d; (void)desc; (void)c; (void)o; return kAudioHardwareUnsupportedOperationError; }
static OSStatus DestroyDevice(AudioServerPlugInDriverRef d, AudioObjectID o) { (void)d; (void)o; return kAudioHardwareUnsupportedOperationError; }
static OSStatus AddDeviceClient(AudioServerPlugInDriverRef d, AudioObjectID o, const AudioServerPlugInClientInfo *c) { (void)d; (void)o; (void)c; return 0; }
static OSStatus RemoveDeviceClient(AudioServerPlugInDriverRef d, AudioObjectID o, const AudioServerPlugInClientInfo *c) { (void)d; (void)o; (void)c; return 0; }
static OSStatus PerformDeviceConfigurationChange(AudioServerPlugInDriverRef d, AudioObjectID o, UInt64 a, void *i) { (void)d; (void)o; (void)a; (void)i; return 0; }
static OSStatus AbortDeviceConfigurationChange(AudioServerPlugInDriverRef d, AudioObjectID o, UInt64 a, void *i) { (void)d; (void)o; (void)a; (void)i; return 0; }

static Boolean HasProperty(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid, const AudioObjectPropertyAddress *a);
static OSStatus GetPropertyDataSize(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid, const AudioObjectPropertyAddress *a,
                                    UInt32 qs, const void *q, UInt32 *size);
static OSStatus GetPropertyData(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid, const AudioObjectPropertyAddress *a, UInt32 qs,
                                const void *q, UInt32 inDataSize, UInt32 *outDataSize, void *outData);

static void trace(AudioObjectID o, const AudioObjectPropertyAddress *a, UInt32 kind, OSStatus r) {
    if (!gControl) return;
    ShengAudioTrace *tr = (ShengAudioTrace *)((uint8_t *)gControl + SHENG_AUDIO_TRACE_OFFSET);
    const UInt32 info = (UInt32)o << 24 | (a->mScope >> 24) << 16 | kind | (r ? 2u : 0u);
    const UInt32 n = tr->count < SHENG_AUDIO_TRACE_SLOTS ? tr->count : SHENG_AUDIO_TRACE_SLOTS;
    for (UInt32 i = 0; i < n; ++i) if (tr->entry[i][0] == a->mSelector && tr->entry[i][1] == info) return;
    if (n < SHENG_AUDIO_TRACE_SLOTS) { tr->entry[n][0] = a->mSelector; tr->entry[n][1] = info; tr->count = n + 1; }
}

static const UInt32 kPadPropHogMode = 0x6f696e6bu; /* kAudioDevicePropertyHogMode ('oink') */

static OSStatus IsPropertySettable(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid, const AudioObjectPropertyAddress *a, Boolean *out) {
    (void)d; (void)pid;
    *out = writesSources(o,a) ||
           ((o == kVolume || o == kDpVolume || o == kHphVolume) && (a->mSelector == kAudioLevelControlPropertyScalarValue || a->mSelector == kAudioLevelControlPropertyDecibelValue)) ||
           ((o == kMute || o == kDpMute || o == kHphMute) && a->mSelector == kAudioBooleanControlPropertyValue) ||
           ((o == kOutStream || o == kInStream || o == kDpOutStream || o == kHphOutStream) &&
            (a->mSelector == kAudioStreamPropertyVirtualFormat || a->mSelector == kAudioStreamPropertyPhysicalFormat || a->mSelector == kAudioStreamPropertyIsActive)) ||
           ((o == kDevice || o == kMicDevice || o == kDpDevice || o == kHphDevice) &&
            (a->mSelector == kAudioDevicePropertyNominalSampleRate || a->mSelector == kPadPropHogMode));
    return HasProperty(d, o, pid, a) ? 0 : kAudioHardwareUnknownPropertyError;
}

// One switch for R2 HAL diagnostics. No IO thread buffer logs.
#ifndef R2_AUDIO_LOG
#define R2_AUDIO_LOG 1
#endif
static const Float32 kMinDb = -60.0f;
static Float32 toDb(Float32 scalar) { const Float32 r = 1.0f - (scalar < 0 ? 0 : scalar > 1 ? 1 : scalar); return kMinDb * r; }
static Float32 toScalar(Float32 db) { return db <= kMinDb ? 0.0f : db >= 0 ? 1.0f : 1.0f - db / kMinDb; }
static Float32 gainFor(Float32 vol) { return vol <= 0.0f ? 0.0f : powf(10.0f, toDb(vol) / 20.0f); }

static OSStatus setProperty(AudioObjectID o, const AudioObjectPropertyAddress *a, UInt32 size, const void *data) {
    if (writesSources(o,a)) return setSources(data, size);
    if ((o == kVolume || o == kDpVolume || o == kHphVolume) && size >= sizeof(Float32)) {
        if (!data) return kAudioHardwareIllegalOperationError;
        Float32 v = *(const Float32 *)data;
        if (!isfinite(v)) return kAudioHardwareIllegalOperationError;
        if (a->mSelector == kAudioLevelControlPropertyDecibelValue) v = toScalar(v);
        else if (a->mSelector != kAudioLevelControlPropertyScalarValue) return kAudioHardwareUnknownPropertyError;
        v = v < 0 ? 0 : v > 1 ? 1 : v;
        if (o == kVolume) {
            if (atomic_exchange(&gVolume, v) == v) return 0;
            if (gControl) {
                ShengAudioDiag *diag = (ShengAudioDiag *)((uint8_t *)gControl + SHENG_AUDIO_DIAG_OFFSET);
                diag->volume_milli = (UInt32)(gVolume * 1000.0f);
                diag->volume_sets += 1;
                if (R2_AUDIO_LOG && (diag->volume_sets==1 || !(diag->volume_sets&255)))
                    os_log(OS_LOG_DEFAULT,"[UniXNU-FIX][Stage-R2][Volume] milli=%{public}u dB_x100=%{public}d",
                           (unsigned)diag->volume_milli,(int)(toDb(v)*100.f));
            }
        } else if (o == kDpVolume) {
            if (atomic_exchange(&gDpVolume, v) == v) return 0;
            if (gDpCtl) gDpCtl->dp_volume_milli = (UInt32)(gDpVolume * 1000.0f);
        } else {
            if (atomic_exchange(&gHphVolume, v) == v) return 0;
            if (gHphCtl) gHphCtl->hph_volume_milli = (UInt32)(gHphVolume * 1000.0f);
        }
        AudioObjectPropertyAddress changed[2] = {
            {kAudioLevelControlPropertyScalarValue, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain},
            {kAudioLevelControlPropertyDecibelValue, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain}
        };
        if (gHost) gHost->PropertiesChanged(gHost, o, 2, changed);
        return 0;
    }
    if ((o == kMute || o == kDpMute || o == kHphMute) && a->mSelector == kAudioBooleanControlPropertyValue && size >= sizeof(UInt32)) {
        if (!data) return kAudioHardwareIllegalOperationError;
        const UInt32 muted = (*(const UInt32 *)data) ? 1u : 0u;
        _Atomic UInt32 *control = o == kMute ? &gMuted : o == kDpMute ? &gDpMuted : &gHphMuted;
        if (atomic_exchange(control, muted) == muted) return 0;
        AudioObjectPropertyAddress changed[1] = {
            {kAudioBooleanControlPropertyValue, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain}
        };
        if (gHost) gHost->PropertiesChanged(gHost, o, 1, changed);
        return 0;
    }
    if ((o == kOutStream || o == kInStream || o == kDpOutStream || o == kHphOutStream) &&
        (a->mSelector == kAudioStreamPropertyVirtualFormat || a->mSelector == kAudioStreamPropertyPhysicalFormat)) {
        if (o == kInStream) {
            // The capture ring presents native interleaved Float32 PCM only.
            // Fully occupied 32-bit lanes have no alignment/padding choice.
            AudioStreamBasicDescription req;
            if (!data || size < sizeof req) return kAudioHardwareBadPropertySizeError;
            memcpy(&req, data, sizeof req);
            const AudioStreamBasicDescription have = format(kMicChannels);
            const UInt32 ignored = kAudioFormatFlagIsPacked | kAudioFormatFlagIsAlignedHigh |
                                   kAudioFormatFlagIsNonMixable;
            return req.mSampleRate == have.mSampleRate && req.mFormatID == have.mFormatID &&
                   !((req.mFormatFlags ^ have.mFormatFlags) & ~ignored) &&
                   req.mBytesPerPacket == have.mBytesPerPacket &&
                   req.mFramesPerPacket == have.mFramesPerPacket &&
                   req.mBytesPerFrame == have.mBytesPerFrame &&
                   req.mChannelsPerFrame == have.mChannelsPerFrame &&
                   req.mBitsPerChannel == have.mBitsPerChannel ? 0 : kAudioDeviceUnsupportedFormatError;
        }
        const AudioStreamBasicDescription *f = data;
        const UInt32 wantCh = streamWidth(o);
        return size >= sizeof *f && f->mSampleRate == kRate && f->mChannelsPerFrame == wantCh ? 0 : kAudioDeviceUnsupportedFormatError;
    }
    if ((o == kDevice || o == kMicDevice || o == kDpDevice || o == kHphDevice) && a->mSelector == kAudioDevicePropertyNominalSampleRate)
        return size >= sizeof(Float64) && *(const Float64 *)data == kRate ? 0 : kAudioDeviceUnsupportedFormatError;
    if ((o == kDevice || o == kMicDevice || o == kDpDevice || o == kHphDevice) && a->mSelector == kPadPropHogMode)
        return size >= sizeof(pid_t) ? 0 : kAudioHardwareBadPropertySizeError;
    if ((o == kOutStream || o == kInStream || o == kDpOutStream || o == kHphOutStream) && a->mSelector == kAudioStreamPropertyIsActive)
        return size >= sizeof(UInt32) ? 0 : kAudioHardwareBadPropertySizeError;
    return kAudioHardwareUnknownPropertyError;
}

static OSStatus SetPropertyData(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid, const AudioObjectPropertyAddress *a, UInt32 qs,
                                const void *q, UInt32 size, const void *data) {
    (void)d; (void)pid; (void)qs; (void)q;
    const OSStatus r = setProperty(o, a, size, data);
    trace(o, a, 1, r);
    return r;
}

static Boolean HasProperty(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid, const AudioObjectPropertyAddress *a) {
    UInt32 size = 0;
    return GetPropertyDataSize(d, o, pid, a, 0, NULL, &size) == 0;
}

static OSStatus GetPropertyDataSize(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid, const AudioObjectPropertyAddress *a,
                                    UInt32 qs, const void *q, UInt32 *size) {
    if (micSelector(o,a) && a->mSelector == kAudioSelectorControlPropertyItemName) {
        *size = sizeof(CFStringRef);
        return 0;
    }
    if (o == kMicDevice && a->mScope == kAudioObjectPropertyScopeGlobal && !a->mElement && a->mSelector == 'MCCs') {
        *size = sizeof(CFDictionaryRef);
        return 0;
    }
    _Alignas(16) UInt8 scratch[1024] = {0};
    UInt32 written = 0;
    OSStatus r = GetPropertyData(d, o, pid, a, qs, q, sizeof scratch, &written, scratch);
    if (r == 0) *size = written;
    return r;
}

static UInt32 objects(AudioObjectID o, AudioObjectPropertyScope scope, AudioObjectID *list) {
    UInt32 n = 0;
    if (o == kPlugIn) {
        list[n++] = kDevice;
        list[n++] = kMicDevice;
        if (dpAvailable()) list[n++] = kDpDevice;
        if (hphAvailable()) list[n++] = kHphDevice;
    } else if (o == kDevice) {
        if (scope != kAudioObjectPropertyScopeInput) {
            list[n++] = kOutStream;
            list[n++] = kVolume;
            list[n++] = kMute;
        }
    } else if (o == kMicDevice) {
        if (scope != kAudioObjectPropertyScopeOutput) {
            list[n++] = kInStream;
            list[n++] = kMicSource;
        }
    } else if (o == kDpDevice) {
        if (scope != kAudioObjectPropertyScopeInput) {
            list[n++] = kDpOutStream;
            list[n++] = kDpVolume;
            list[n++] = kDpMute;
        }
    } else if (o == kHphDevice) {
        if (scope != kAudioObjectPropertyScopeInput) {
            list[n++] = kHphOutStream;
            list[n++] = kHphVolume;
            list[n++] = kHphMute;
        }
    }
    return n;
}

static CFStringRef dpDeviceName(void) {
    if (gDpCtl && gDpCtl->dp_name[0]) {
        CFStringRef s = CFStringCreateWithCString(kCFAllocatorDefault, gDpCtl->dp_name, kCFStringEncodingUTF8);
        if (s) return s;
    }
    return CFSTR("DisplayPort Audio");
}

static OSStatus propertyData(AudioObjectID o, const AudioObjectPropertyAddress *a, UInt32 qs, const void *q, UInt32 inDataSize,
                             UInt32 *outDataSize, void *outData) {
    const AudioObjectPropertySelector s = a->mSelector;
    if (micSelector(o,a)) {
        switch (s) {
        case kAudioObjectPropertyBaseClass: REPLY(AudioClassID, kAudioSelectorControlClassID);
        case kAudioObjectPropertyClass: REPLY(AudioClassID, kAudioDataSourceControlClassID);
        case kAudioObjectPropertyOwner: REPLY(AudioObjectID, kMicDevice);
        case kAudioObjectPropertyName: REPLY_STR("Microphone Source");
        case kAudioObjectPropertyOwnedObjects: *outDataSize = 0; return 0;
        case kAudioControlPropertyScope: REPLY(AudioObjectPropertyScope, kAudioObjectPropertyScopeInput);
        case kAudioControlPropertyElement: REPLY(AudioObjectPropertyElement, kAudioObjectPropertyElementMain);
        case kAudioSelectorControlPropertyItemName: {
            if (!q || qs != sizeof(UInt32)) return kAudioHardwareBadPropertySizeError;
            UInt32 item;
            memcpy(&item, q, sizeof item);
            switch (item) {
            case 'imic': REPLY_STR("Internal");
            case 'smic': REPLY_STR("Secondary");
            case 'fmic': REPLY_STR("Front");
            case 'lmic': REPLY_STR("Left");
            default: return kAudioHardwareIllegalOperationError;
            }
        }
        }
    }
    const int current = writesSources(o,a);
    if (current || (micSelector(o,a) && s == kAudioSelectorControlPropertyAvailableItems) ||
        (micScope(o,a) && s == 'ssc#')) {
        // A HAL activation probe may request only the leading UInt32.
        // Keep the advertised array size and all selected sources intact.
        // Copy a whole-item prefix exactly as for streams and control lists.
        const UInt32 capacity = inDataSize / sizeof(UInt32);
        *outDataSize = 0;
        if (!capacity || !outData) return kAudioHardwareBadPropertySizeError;
        pthread_mutex_lock(&gSourceLock);
        const UInt32 available = current ? gSourceCount : kMicChannels;
        const UInt32 count = capacity < available ? capacity : available;
        const UInt32 bytes = count * sizeof(UInt32);
        memcpy(outData, current ? gSources : kSources, bytes);
        pthread_mutex_unlock(&gSourceLock);
        *outDataSize = bytes;
        if (count < available) {
            static atomic_uint seen;
            const unsigned bit = 1u << ((o == kMicSource ? 2u : 0u) + (current ? 1u : 0u));
            if (!(atomic_fetch_or_explicit(&seen, bit, memory_order_relaxed) & bit))
                os_log(OS_LOG_DEFAULT, "opd-mic-read: object=%{public}u selector=%{public}u capacity=%{public}u returned=%{public}u total=%{public}u",
                       (unsigned)o,(unsigned)s,(unsigned)inDataSize,(unsigned)bytes,
                       (unsigned)(available * sizeof(UInt32)));
        }
        return 0;
    }
    if (o == kMicDevice && a->mScope == kAudioObjectPropertyScopeGlobal && !a->mElement) {
        if (s == kAudioObjectPropertyCustomPropertyInfoList) {
            const AudioServerPlugInCustomPropertyInfo p = {
                'MCCs', kAudioServerPlugInCustomPropertyDataTypeCFPropertyList,
                kAudioServerPlugInCustomPropertyDataTypeNone};
            REPLY(AudioServerPlugInCustomPropertyInfo, p);
        }
        if (s == 'MCCs') {
            if (inDataSize < sizeof(CFDictionaryRef)) return kAudioHardwareBadPropertySizeError;
            const int channels = kMicChannels;
            CFNumberRef n = CFNumberCreate(NULL,kCFNumberIntType,&channels);
            if (!n) return kAudioHardwareUnspecifiedError;
            const void *keys[] = { CFSTR("MaxInputChannelCount") }, *values[] = { n };
            CFDictionaryRef dict = CFDictionaryCreate(NULL,keys,values,1,
                    &kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
            CFRelease(n);
            if (!dict) return kAudioHardwareUnspecifiedError;
            REPLY(CFDictionaryRef, dict);
        }
    }
    if (o <= kMaxObject && (s == kAudioObjectPropertyCustomPropertyInfoList || ((s == kAudioPlugInPropertyBoxList ||
        s == kAudioPlugInPropertyClockDeviceList) && o == kPlugIn) ||
        ((s == 'taps') && (o == kOutStream || o == kInStream || o == kDpOutStream || o == kHphOutStream)))) {
        *outDataSize = 0;
        return 0;
    }
    switch (o) {
    case kMicSource: return kAudioHardwareUnknownPropertyError;
    case kPlugIn:
        switch (s) {
        case kAudioObjectPropertyBaseClass: REPLY(AudioClassID, kAudioObjectClassID);
        case kAudioObjectPropertyClass: REPLY(AudioClassID, kAudioPlugInClassID);
        case kAudioObjectPropertyOwner: REPLY(AudioObjectID, kAudioObjectUnknown);
        case kAudioObjectPropertyManufacturer: REPLY_STR("UniXNU");
        case kAudioObjectPropertyOwnedObjects:
        case kAudioPlugInPropertyDeviceList: {
            AudioObjectID list[4];
            UInt32 n = objects(kPlugIn, kAudioObjectPropertyScopeGlobal, list);
            UInt32 out = 0;
            for (UInt32 i = 0; i < n && (out + 1) * sizeof(AudioObjectID) <= inDataSize; ++i)
                ((AudioObjectID *)outData)[out++] = list[i];
            *outDataSize = out * (UInt32)sizeof(AudioObjectID);
            return 0;
        }
        case kAudioPlugInPropertyTranslateUIDToDevice: {
            CFStringRef uid = qs >= sizeof(CFStringRef) ? *(const CFStringRef *)q : NULL;
            AudioObjectID id = kAudioObjectUnknown;
            if (uid && CFStringCompare(uid, CFSTR(kDeviceUID), 0) == kCFCompareEqualTo) id = kDevice;
            else if (uid && CFStringCompare(uid, CFSTR(kMicDeviceUID), 0) == kCFCompareEqualTo) id = kMicDevice;
            else if (uid && dpAvailable() && CFStringCompare(uid, CFSTR(kDpDeviceUID), 0) == kCFCompareEqualTo) id = kDpDevice;
            else if (uid && hphAvailable() && CFStringCompare(uid, CFSTR(kHphDeviceUID), 0) == kCFCompareEqualTo) id = kHphDevice;
            REPLY(AudioObjectID, id);
        }
        case kAudioPlugInPropertyResourceBundle: REPLY_STR("");
        default: return kAudioHardwareUnknownPropertyError;
        }
    case kDevice:
    case kMicDevice:
    case kDpDevice:
    case kHphDevice: {
        const int isMic = (o == kMicDevice);
        const int isDp = (o == kDpDevice);
        const int isHph = (o == kHphDevice);
        const int isOutOnly = !isMic;
        switch (s) {
        case kAudioObjectPropertyBaseClass: REPLY(AudioClassID, kAudioObjectClassID);
        case kAudioObjectPropertyClass: REPLY(AudioClassID, kAudioDeviceClassID);
        case kAudioObjectPropertyOwner: REPLY(AudioObjectID, kPlugIn);
        case kAudioObjectPropertyName:
            if (isMic) REPLY_STR("Built-In Microphone");
            if (isDp) REPLY(CFStringRef, dpDeviceName());
            if (isHph) REPLY_STR("External Headphones");
            REPLY_STR("Speaker");
        case kAudioObjectPropertyManufacturer: REPLY_STR("UniXNU");
        case kAudioDevicePropertyDeviceUID:
            if (isMic) REPLY_STR(kMicDeviceUID);
            if (isDp) REPLY_STR(kDpDeviceUID);
            if (isHph) REPLY_STR(kHphDeviceUID);
            REPLY_STR(kDeviceUID);
        case kAudioDevicePropertyModelUID:
            if (isMic) REPLY_STR(kMicModelUID);
            if (isDp) REPLY_STR(kDpModelUID);
            if (isHph) REPLY_STR(kHphModelUID);
            REPLY_STR(kModelUID);
        case kAudioObjectPropertyModelName:
            if (isMic) REPLY_STR("Digital Mic");
            if (isDp) REPLY_STR("DisplayPort Audio");
            if (isHph) REPLY_STR("External Headphones");
            REPLY_STR("Speaker");
        case kAudioObjectPropertySerialNumber:
            if (isMic) REPLY_STR("0004");
            if (isDp) REPLY_STR("0002");
            if (isHph) REPLY_STR("0003");
            REPLY_STR("0001");
        case kAudioObjectPropertyFirmwareVersion: REPLY_STR("1.0");
        case kAudioObjectPropertyIdentify: REPLY(UInt32, 0);
        case 'accs': REPLY(UInt32, 0);
        case 'auto': REPLY(UInt32, 0);
        case kAudioObjectPropertyElementName: REPLY_STR("");
        case kAudioDevicePropertyConfigurationApplication: REPLY_STR("com.apple.Preferences");
        case kAudioDevicePropertyTransportType:
            REPLY(UInt32, isDp ? kAudioDeviceTransportTypeDisplayPort :
                          isHph ? kAudioDeviceTransportTypeUSB :
                          kAudioDeviceTransportTypeBuiltIn);
        case kPadPropHogMode:
            REPLY(pid_t, -1);
        case kAudioDevicePropertyRelatedDevices: REPLY(AudioObjectID, o);
        case kAudioDevicePropertyClockDomain:
            REPLY(UInt32, isDp ? 2u : isHph ? 3u : 1u);
        case kAudioDevicePropertyDeviceIsAlive:
            REPLY(UInt32, isDp ? (UInt32)dpAvailable() : isHph ? (UInt32)hphAvailable() : 1u);
        case kAudioDevicePropertyDeviceIsRunning:
            REPLY(UInt32, (isMic ? gMicIoUsers : isDp ? gDpIoUsers : isHph ? gHphIoUsers : gIoUsers) > 0);
        case kAudioDevicePropertyDeviceCanBeDefaultDevice:
            if (isOutOnly && a->mScope == kAudioObjectPropertyScopeInput) REPLY(UInt32, 0);
            if (isMic && a->mScope == kAudioObjectPropertyScopeOutput) REPLY(UInt32, 0);
            REPLY(UInt32, 1);
        case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice:
            if (isOutOnly && a->mScope == kAudioObjectPropertyScopeInput) REPLY(UInt32, 0);
            if (isMic && a->mScope == kAudioObjectPropertyScopeOutput) REPLY(UInt32, 0);
            REPLY(UInt32, 1);
        case kAudioDevicePropertyLatency: REPLY(UInt32, latencyFrames(isMic ? kAudioObjectPropertyScopeInput : a->mScope));
        case kAudioDevicePropertySafetyOffset: REPLY(UInt32, isMic ? R3_MIC_SAFE : PAD_AUDIO_SAFETY_OFFSET_FRAMES);
        case kAudioDevicePropertyNominalSampleRate: REPLY(Float64, kRate);
        case kAudioDevicePropertyAvailableNominalSampleRates: REPLY(AudioValueRange, ((AudioValueRange){kRate, kRate}));
        case kAudioDevicePropertyIsHidden: REPLY(UInt32, 0);
        case kAudioDevicePropertyZeroTimeStampPeriod: REPLY(UInt32, kZeroPeriod);
        case kAudioDevicePropertyClockIsStable: REPLY(UInt32, 1);
        case kAudioDevicePropertyClockAlgorithm: REPLY(UInt32, kAudioDeviceClockAlgorithmRaw);
        case kAudioDevicePropertyPreferredChannelsForStereo: {
            if (inDataSize < 2 * sizeof(UInt32)) return kAudioHardwareBadPropertySizeError;
            const UInt32 ch = streamWidth(o);
            ((UInt32 *)outData)[0] = 1;
            ((UInt32 *)outData)[1] = ch >= 2 ? 2 : 1;
            *outDataSize = 2 * sizeof(UInt32);
            return 0;
        }
        case kAudioDevicePropertyPreferredChannelLayout: {
            const UInt32 channels = streamWidth(o);
            const UInt32 bytes = (UInt32)(offsetof(AudioChannelLayout, mChannelDescriptions) + channels * sizeof(AudioChannelDescription));
            if (inDataSize < bytes) return kAudioHardwareBadPropertySizeError;
            AudioChannelLayout *l = outData;
            memset(l, 0, bytes);
            l->mChannelLayoutTag = kAudioChannelLayoutTag_UseChannelDescriptions;
            l->mNumberChannelDescriptions = channels;
            for (UInt32 i=0; i<channels; ++i)
                l->mChannelDescriptions[i].mChannelLabel = channels == 2 ?
                    (i ? kAudioChannelLabel_Right : kAudioChannelLabel_Left) : kAudioChannelLabel_Discrete_0 + i;
            *outDataSize = bytes;
            return 0;
        }
        case kAudioObjectPropertyOwnedObjects:
        case kAudioDevicePropertyStreams:
        case kAudioObjectPropertyControlList: {
            AudioObjectID list[4];
            UInt32 n = objects(o, a->mScope, list), out = 0;
            const int filter = (o == kMicDevice && s == kAudioObjectPropertyOwnedObjects && qs);
            if (filter && (!q || qs % sizeof(AudioClassID))) return kAudioHardwareBadPropertySizeError;
            for (UInt32 i = 0; i < n; ++i) {
                if (filter && !micClassMatches(list[i],q,qs)) continue;
                const int isCtrl = (list[i] == kMicSource || list[i] == kVolume || list[i] == kMute ||
                                    list[i] == kDpVolume || list[i] == kDpMute ||
                                    list[i] == kHphVolume || list[i] == kHphMute);
                if (s == kAudioDevicePropertyStreams && isCtrl) continue;
                if (s == kAudioObjectPropertyControlList && !isCtrl) continue;
                if ((out + 1) * sizeof(AudioObjectID) > inDataSize) break;
                ((AudioObjectID *)outData)[out++] = list[i];
            }
            *outDataSize = out * (UInt32)sizeof(AudioObjectID);
            return 0;
        }
        default: return kAudioHardwareUnknownPropertyError;
        }
    }
    case kOutStream:
    case kInStream:
    case kDpOutStream:
    case kHphOutStream: {
        const UInt32 channels = streamWidth(o);
        switch (s) {
        case kAudioObjectPropertyBaseClass: REPLY(AudioClassID, kAudioObjectClassID);
        case kAudioObjectPropertyClass: REPLY(AudioClassID, kAudioStreamClassID);
        case kAudioObjectPropertyOwner:
            REPLY(AudioObjectID, o == kInStream ? kMicDevice : o == kDpOutStream ? kDpDevice : o == kHphOutStream ? kHphDevice : kDevice);
        case kAudioObjectPropertyName:
            if (o == kOutStream) REPLY_STR("Speaker");
            if (o == kDpOutStream) REPLY_STR("DisplayPort Output");
            if (o == kHphOutStream) REPLY_STR("External Headphones");
            REPLY_STR("Microphone");
        case kAudioObjectPropertyOwnedObjects: *outDataSize = 0; return 0;
        case kAudioStreamPropertyIsActive: REPLY(UInt32, 1);
        case kAudioStreamPropertyDirection: REPLY(UInt32, o == kInStream);
        case kAudioStreamPropertyTerminalType:
            REPLY(UInt32, o == kInStream ? kAudioStreamTerminalTypeMicrophone :
                          o == kDpOutStream ? kAudioStreamTerminalTypeDisplayPort :
                          o == kHphOutStream ? kAudioStreamTerminalTypeHeadphones :
                          kAudioStreamTerminalTypeSpeaker);
        case kAudioStreamPropertyStartingChannel: REPLY(UInt32, 1);
        case kAudioStreamPropertyLatency: REPLY(UInt32, 0);
        case kAudioStreamPropertyVirtualFormat:
        case kAudioStreamPropertyPhysicalFormat: REPLY(AudioStreamBasicDescription, format(channels));
        case kAudioStreamPropertyAvailableVirtualFormats:
        case kAudioStreamPropertyAvailablePhysicalFormats: {
            AudioStreamRangedDescription r = {format(channels), {kRate, kRate}};
            REPLY(AudioStreamRangedDescription, r);
        }
        default: return kAudioHardwareUnknownPropertyError;
        }
    }
    case kVolume:
    case kDpVolume:
    case kHphVolume: {
        const Float32 vol = (o == kDpVolume) ? gDpVolume : (o == kHphVolume) ? gHphVolume : gVolume;
        switch (s) {
        case kAudioObjectPropertyBaseClass: REPLY(AudioClassID, kAudioLevelControlClassID);
        case kAudioObjectPropertyClass: REPLY(AudioClassID, kAudioVolumeControlClassID);
        case kAudioObjectPropertyOwner:
            REPLY(AudioObjectID, o == kDpVolume ? kDpDevice : o == kHphVolume ? kHphDevice : kDevice);
        case kAudioObjectPropertyOwnedObjects: *outDataSize = 0; return 0;
        case kAudioControlPropertyScope: REPLY(AudioObjectPropertyScope, kAudioObjectPropertyScopeOutput);
        case kAudioControlPropertyElement: REPLY(AudioObjectPropertyElement, kAudioObjectPropertyElementMain);
        case kAudioLevelControlPropertyScalarValue: REPLY(Float32, vol);
        case kAudioLevelControlPropertyDecibelValue: REPLY(Float32, toDb(vol));
        case kAudioLevelControlPropertyDecibelRange: REPLY(AudioValueRange, ((AudioValueRange){kMinDb, 0.0}));
        case kAudioLevelControlPropertyConvertScalarToDecibels:
            if (inDataSize < sizeof(Float32)) return kAudioHardwareBadPropertySizeError;
            *(Float32 *)outData = toDb(*(Float32 *)outData); *outDataSize = sizeof(Float32); return 0;
        case kAudioLevelControlPropertyConvertDecibelsToScalar:
            if (inDataSize < sizeof(Float32)) return kAudioHardwareBadPropertySizeError;
            *(Float32 *)outData = toScalar(*(Float32 *)outData); *outDataSize = sizeof(Float32); return 0;
        default: return kAudioHardwareUnknownPropertyError;
        }
    }
    case kMute:
    case kDpMute:
    case kHphMute: {
        const UInt32 muted = (o == kDpMute) ? gDpMuted : (o == kHphMute) ? gHphMuted : gMuted;
        switch (s) {
        case kAudioObjectPropertyBaseClass: REPLY(AudioClassID, kAudioBooleanControlClassID);
        case kAudioObjectPropertyClass: REPLY(AudioClassID, kAudioMuteControlClassID);
        case kAudioObjectPropertyOwner:
            REPLY(AudioObjectID, o == kDpMute ? kDpDevice : o == kHphMute ? kHphDevice : kDevice);
        case kAudioObjectPropertyOwnedObjects: *outDataSize = 0; return 0;
        case kAudioControlPropertyScope: REPLY(AudioObjectPropertyScope, kAudioObjectPropertyScopeOutput);
        case kAudioControlPropertyElement: REPLY(AudioObjectPropertyElement, kAudioObjectPropertyElementMain);
        case kAudioBooleanControlPropertyValue: REPLY(UInt32, muted);
        default: return kAudioHardwareUnknownPropertyError;
        }
    }
    default:
        return kAudioHardwareBadObjectError;
    }
}

static OSStatus GetPropertyData(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid, const AudioObjectPropertyAddress *a, UInt32 qs,
                                const void *q, UInt32 inDataSize, UInt32 *outDataSize, void *outData) {
    (void)d; (void)pid;
    const OSStatus r = propertyData(o, a, qs, q, inDataSize, outDataSize, outData);
    if (r == kAudioHardwareBadPropertySizeError &&
        (o == kMicSource || o == kInStream || o == kMicDevice)) {
        // Bound cold-start diagnostics. No caller, audio, qualifier or item data.
        static atomic_uint failures;
        if (atomic_fetch_add_explicit(&failures, 1u, memory_order_relaxed) < 8u)
            os_log(OS_LOG_DEFAULT, "opd-mic-size: object=%{public}u selector=%{public}u capacity=%{public}u qualifier=%{public}u",
                   (unsigned)o,(unsigned)a->mSelector,(unsigned)inDataSize,(unsigned)qs);
    }
    trace(o, a, 0, r);
    return r;
}

// Per-session diagnostics only. The existing capture generation tags a
// four-bit logical-channel mask so a late callback cannot mark a new take.
// The closed sentinel overlaps neither a valid tag nor a channel bit.
enum { kSignalAll = (1u << kMicChannels) - 1u, kSignalClosed = kSignalAll + 1u };
static _Atomic uint64_t opdSignalState = kSignalClosed;

static void opdBeginSignals(uint32_t seq) {
    // StartInput returns with 4n+3 pending or 4n+4 ready, including wrap.
    const uint32_t ready = (seq + 3u) & ~3u;
    atomic_store_explicit(&opdSignalState, (uint64_t)ready << 32, memory_order_release);
}

static unsigned opdEndSignals(void) {
    return (unsigned)atomic_exchange_explicit(&opdSignalState, kSignalClosed,
                                              memory_order_acq_rel) & kSignalAll;
}

static void opdCollectSignals(uint32_t generation, const Float32 *dst, UInt32 frames) {
    const uint64_t tag = (uint64_t)generation << 32;
    uint64_t prior = atomic_load_explicit(&opdSignalState, memory_order_acquire);
    if ((prior & ~(uint64_t)kSignalAll) != tag || prior == (tag | kSignalAll)) return;
    // Only called after all copy checks. Missing slots in dst are zero.
    unsigned bits = (unsigned)prior;
    for (UInt32 i = 0; i < frames && bits != kSignalAll; ++i)
        for (unsigned n = 0; n < kMicChannels; ++n)
            if (dst[(size_t)i * kMicChannels + n] != 0.0f) bits |= 1u << n;
    // Each competing update can only add a bit, or retire the generation.
    while ((prior & ~(uint64_t)kSignalAll) == tag && (prior | bits) != prior) {
        if (atomic_compare_exchange_strong_explicit(&opdSignalState, &prior, prior | bits,
                                                   memory_order_relaxed, memory_order_relaxed)) return;
    }
}

static OSStatus StartIO(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client) {
    (void)d; (void)client;
    if (o != kDevice && o != kMicDevice && o != kDpDevice && o != kHphDevice) return kAudioHardwareBadObjectError;
    pthread_mutex_lock(&gLock);
    OSStatus r = 0;
    if (o == kDevice) {
        if (gIoUsers == 0) {
            if (connectService() || !gControl) r = kAudioHardwareNotRunningError;
            else if (call(ShengAudioStartOutput) != KERN_SUCCESS) r = kAudioHardwareNotRunningError;
            else {
                gLocalAnchor[PadAudioClkSpeaker] = mach_absolute_time();
                gZeroSeed++;
            }
        }
        if (!r) gIoUsers++;
    } else if (o == kMicDevice) {
        if (gMicIoUsers == 0) {
            r3Early=0; r3Stale=0; r3Valid=0; r3Invalid=0; r4GapFrames=0;
            if (connectService() || !gControl) r = kAudioHardwareNotRunningError;
            else if (call(ShengAudioStartInput) != KERN_SUCCESS) r = kAudioHardwareNotRunningError;
            else {
                if (R2_AUDIO_LOG) opdBeginSignals(__atomic_load_n(&gControl->in_seq, __ATOMIC_ACQUIRE));
                atomic_store_explicit(&gMicLocalAnchor,
                    __atomic_load_n(&gControl->in_anchor_host, __ATOMIC_ACQUIRE), memory_order_release);
                os_log(OS_LOG_DEFAULT, "opd-mic-source: started=1 channels=%u", (unsigned)kMicChannels);
            }
        }
        if (R2_AUDIO_LOG && !gMicIoUsers) {
            static unsigned errors;
            if (!r || !(errors++ & 63u))
                os_log(OS_LOG_DEFAULT,"[UniXNU-FIX][Stage-R2][Mic] StartIO channels=%{public}u rc=%{public}d",
                       (unsigned)kMicChannels,(int)r);
        }
        if (!r) gMicIoUsers++;
    } else if (o == kDpDevice) {
        if (gDpIoUsers == 0) {
            if (connectService() || !gControl || !gDpOut || !dpAvailable()) r = kAudioHardwareNotRunningError;
            else if (call(PadAudioStartDpOutput) != KERN_SUCCESS) r = kAudioHardwareNotRunningError;
            else {
                gLocalAnchor[PadAudioClkDp] = mach_absolute_time();
                gDpZeroSeed++;
            }
        }
        if (!r) gDpIoUsers++;
    } else {
        if (gHphIoUsers == 0) {
            if (connectService() || !gControl || !gHphOut || !hphAvailable()) r = kAudioHardwareNotRunningError;
            else if (call(PadAudioStartHphOutput) != KERN_SUCCESS) r = kAudioHardwareNotRunningError;
            else {
                gLocalAnchor[PadAudioClkHph] = mach_absolute_time();
                gHphZeroSeed++;
            }
        }
        if (!r) gHphIoUsers++;
    }
    pthread_mutex_unlock(&gLock);
    return r;
}

static OSStatus StopIO(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client) {
    (void)d; (void)client;
    pthread_mutex_lock(&gLock);
    if (o == kDevice && gIoUsers && --gIoUsers == 0) {
        call(ShengAudioStopOutput);
    } else if (o == kMicDevice && gMicIoUsers && --gMicIoUsers == 0) {
        const unsigned nonzeroMask = R2_AUDIO_LOG ? opdEndSignals() : 0u;
        const unsigned r3Signal = nonzeroMask != 0;
        const int stop=(int)call(ShengAudioStopInput);
        if (R2_AUDIO_LOG && gControl) {
            ShengAudioDiag *diag=(ShengAudioDiag *)((uint8_t *)gControl+SHENG_AUDIO_DIAG_OFFSET);
            os_log(OS_LOG_DEFAULT,"[UniXNU-FIX][Stage-R2][Mic] StopIO rc=%{public}d misses=%{public}llu",
                   stop,(unsigned long long)diag->in_misses);
            os_log(OS_LOG_DEFAULT,"[UniXNU-FIX][Stage-R3][Mic] safe=%{public}u valid_frames=%{public}llu nonzero=%{public}u early=%{public}llu stale=%{public}llu invalid=%{public}llu gap_frames=%{public}llu rc=%{public}d nonzero_mask=%{public}u",
                (unsigned)R3_MIC_SAFE,(unsigned long long)r3Valid,(unsigned)r3Signal,
                (unsigned long long)r3Early,(unsigned long long)r3Stale,(unsigned long long)r3Invalid,(unsigned long long)r4GapFrames,stop,nonzeroMask);
        }
    } else if (o == kDpDevice && gDpIoUsers && --gDpIoUsers == 0) {
        call(PadAudioStopDpOutput);
    } else if (o == kHphDevice && gHphIoUsers && --gHphIoUsers == 0) {
        call(PadAudioStopHphOutput);
    }
    pthread_mutex_unlock(&gLock);
    return 0;
}

static inline uint64_t slewTargetHwFrames(uint64_t wrap) {
    return wrap * (uint64_t)kZeroPeriod;
}

static OSStatus GetZeroTimeStamp(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client, Float64 *sampleTime, UInt64 *hostTime, UInt64 *seed) {
    (void)d; (void)client;
    if (!gControl || !gClk) return kAudioHardwareNotRunningError;
    if (o == kMicDevice) {
        // A fresh host-time anchor names this timeline. Take one snapshot
        // before reading the clock, even when a new StartIO races this call.
        const uint64_t start = atomic_load_explicit(&gMicLocalAnchor, memory_order_acquire);
        const uint64_t now = mach_absolute_time();
        const uint64_t anchor = start ? start : now;
        const uint64_t elapsedFrames = (now > anchor) ? (uint64_t)((Float64)(now - anchor) / gHostTicksPerFrame) : 0u;
        const uint64_t w = elapsedFrames / (uint64_t)kZeroPeriod;
        uint64_t targetHost = anchor + (uint64_t)((Float64)(w * (uint64_t)kZeroPeriod) * gHostTicksPerFrame);
        if (targetHost > now) targetHost = now;
        *sampleTime = (Float64)(w * (uint64_t)kZeroPeriod);
        *hostTime = targetHost;
        *seed = start ? start : 1u;
        return 0;
    }
    const unsigned idx = (o == kDpDevice) ? PadAudioClkDp : (o == kHphDevice) ? PadAudioClkHph : PadAudioClkSpeaker;
    const PadAudioClockEntry *ce = &gClk[idx];
    uint32_t seq, active;
    uint64_t kSeed, anchor, st, ht, wraps;
    for (unsigned tries = 0; tries < 64u; ++tries) {
        seq = __atomic_load_n(&ce->seq, __ATOMIC_ACQUIRE);
        if (seq & 1u) continue;
        active = ce->active;
        kSeed = ce->seed;
        anchor = ce->anchor_host;
        st = ce->sample_time;
        ht = ce->host_time;
        wraps = ce->wrap_count;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (seq == __atomic_load_n(&ce->seq, __ATOMIC_RELAXED)) break;
    }
    const uint64_t now = mach_absolute_time();
    const uint64_t localSeed = (o == kDpDevice) ? gDpZeroSeed : (o == kHphDevice) ? gHphZeroSeed : gZeroSeed;
    if (!anchor) anchor = gLocalAnchor[idx] ? gLocalAnchor[idx] : gControl->out_anchor_host;
    const uint64_t outSeed = (kSeed ? kSeed : 1u) + localSeed;
    const uint64_t periodTicks = (uint64_t)(gHostTicksPerFrame * (Float64)kZeroPeriod);

    /* When kernel ADSP DMA has stamped at least one recent wrap, return it directly so
     * CoreAudio HALS_IORawClock locks 1:1 to the ADSP LPASS oscillator (zero drift/resync). */
    if (active && ht > 0 && now >= ht && (now - ht) < 2u * periodTicks) {
        *sampleTime = (Float64)st;
        *hostTime = ht;
        *seed = outSeed;
        return 0;
    }

    /* Startup (before Wrap 1) or fallback if DMA wraps haven't arrived yet: compute the exact
     * same 3-wrap slewed ZTS from anchor_host (or continue cleanly from the last DMA wrap). */
    if (active && ht > 0 && now > ht) {
        const uint64_t extraWraps = (now - ht) / (periodTicks ? periodTicks : 1u);
        *sampleTime = (Float64)(st + extraWraps * (uint64_t)kZeroPeriod);
        *hostTime = ht + extraWraps * periodTicks;
        *seed = outSeed;
        return 0;
    }

    const uint64_t elapsedFrames = (now > anchor) ? (uint64_t)((Float64)(now - anchor) / gHostTicksPerFrame) : 0u;
    uint64_t w = wraps;
    while (elapsedFrames >= slewTargetHwFrames(w + 1u)) {
        ++w;
    }
    const uint64_t targetHw = slewTargetHwFrames(w);
    uint64_t targetHost = anchor + (uint64_t)((Float64)targetHw * gHostTicksPerFrame);
    if (targetHost > now) targetHost = now;
    if (w == wraps && ht > 0 && targetHost < ht) targetHost = ht;
    *sampleTime = (Float64)(w * (uint64_t)kZeroPeriod);
    *hostTime = targetHost;
    *seed = outSeed;
    return 0;
}

static OSStatus WillDoIOOperation(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client, UInt32 op, Boolean *will, Boolean *inPlace) {
    (void)d; (void)client;
    if (o == kMicDevice) *will = (op == kAudioServerPlugInIOOperationReadInput);
    else *will = (op == kAudioServerPlugInIOOperationWriteMix);
    *inPlace = true;
    return 0;
}

static OSStatus BeginIOOperation(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client, UInt32 op, UInt32 frames, const AudioServerPlugInIOCycleInfo *info) {
    (void)d; (void)o; (void)client; (void)op; (void)frames; (void)info; return 0;
}

static inline int16_t toS16(Float32 v) { v *= 32767.0f; return (int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : v); }

/* Lock-free atomic stereo-pair saturating mix: safe across concurrent coreaudiod
 * HALS_IOContext threads (e.g. Music + System Sound) and kernel atomic-exchange drain. */
static inline void mixStereoAtomic(int16_t *dstPair, Float32 fl, Float32 fr) {
    const int32_t dl = (int32_t)toS16(fl);
    const int32_t dr = (int32_t)toS16(fr);
    if (dl == 0 && dr == 0) return;
    _Atomic uint32_t *slot = (_Atomic uint32_t *)(void *)dstPair;
    uint32_t oldv = atomic_load_explicit(slot, memory_order_relaxed);
    for (;;) {
        int32_t l = (int32_t)(int16_t)(oldv & 0xFFFFu) + dl;
        int32_t r = (int32_t)(int16_t)(oldv >> 16) + dr;
        if (l > 32767) l = 32767; else if (l < -32768) l = -32768;
        if (r > 32767) r = 32767; else if (r < -32768) r = -32768;
        const uint32_t newv = ((uint32_t)(uint16_t)(int16_t)l) |
                              (((uint32_t)(uint16_t)(int16_t)r) << 16);
        if (atomic_compare_exchange_weak_explicit(slot, &oldv, newv,
                                                  memory_order_acq_rel,
                                                  memory_order_relaxed)) {
            break;
        }
    }
}

static inline void atomicMaxU64(volatile uint64_t *target, uint64_t val) {
    uint64_t cur = __atomic_load_n(target, __ATOMIC_RELAXED);
    while (val > cur && !__atomic_compare_exchange_n(target, &cur, val, 1, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
    }
}

static OSStatus DoIOOperation(AudioServerPlugInDriverRef d, AudioObjectID o, AudioObjectID stream, UInt32 client, UInt32 op, UInt32 frames,
                              const AudioServerPlugInIOCycleInfo *info, void *main, void *secondary) {
    (void)d; (void)o; (void)client; (void)secondary;
    if (!gControl) return 0;
    const uint64_t host = mach_absolute_time();
    const uint64_t anchor = o == kMicDevice ? gMicLocalAnchor : (gClk && gClk[PadAudioClkSpeaker].anchor_host)
                                ? gClk[PadAudioClkSpeaker].anchor_host
                                : gControl->out_anchor_host;
    const int64_t nowFrames = host > anchor ? (int64_t)((Float64)(host - anchor) / gHostTicksPerFrame) : 0;
    ShengAudioDiag *diag = (ShengAudioDiag *)((uint8_t *)gControl + SHENG_AUDIO_DIAG_OFFSET);
    if (op == kAudioServerPlugInIOOperationWriteMix && stream == kOutStream) {
        const int32_t ahead = (int32_t)((int64_t)info->mOutputTime.mSampleTime - nowFrames);
        const int32_t skew = (int32_t)((int64_t)info->mCurrentTime.mSampleTime - nowFrames);
        const uint32_t prevW = __atomic_fetch_add(&diag->writes, 1u, __ATOMIC_RELAXED);
        if (!prevW || skew < diag->skew_min) diag->skew_min = skew;
        if (!prevW || skew > diag->skew_max) diag->skew_max = skew;
        if (!prevW || ahead < diag->ahead_min) diag->ahead_min = ahead;
        if (!prevW || ahead > diag->ahead_max) diag->ahead_max = ahead;
        diag->io_frames = frames;
        const Float32 *src = main;
        uint64_t t = (uint64_t)info->mOutputTime.mSampleTime;
        const Float32 g = gMuted ? 0.0f : gainFor(gVolume);
        Float32 peak = 0;
        for (UInt32 i = 0; i < 2 * frames; ++i) { const Float32 v = fabsf(src[i]); if (v > peak) peak = v; }
        const UInt32 p = (UInt32)(fminf(peak, 1.0f) * 32767.0f);
        if (p > diag->mix_peak) diag->mix_peak = p;
        for (UInt32 i = 0; i < frames; ++i, ++t) {
            mixStereoAtomic(gOut + 2 * (t % SHENG_AUDIO_RING_FRAMES), src[2 * i] * g, src[2 * i + 1] * g);
        }
        atomicMaxU64(&gControl->out_written, t);
        __atomic_store_n(&gControl->out_written_host, host, __ATOMIC_RELEASE);
    } else if (op == kAudioServerPlugInIOOperationWriteMix && stream == kDpOutStream && gDpOut && gDpCtl) {
        __atomic_fetch_add(&gDpCtl->dp_writes, 1u, __ATOMIC_RELAXED);
        const Float32 *src = main;
        uint64_t t = (uint64_t)info->mOutputTime.mSampleTime;
        const Float32 g = gDpMuted ? 0.0f : gainFor(gDpVolume);
        Float32 peak = 0;
        for (UInt32 i = 0; i < 2 * frames; ++i) { const Float32 v = fabsf(src[i]); if (v > peak) peak = v; }
        const UInt32 p = (UInt32)(fminf(peak, 1.0f) * 32767.0f);
        if (p > gDpCtl->dp_mix_peak) gDpCtl->dp_mix_peak = p;
        for (UInt32 i = 0; i < frames; ++i, ++t) {
            mixStereoAtomic(gDpOut + 2 * (t % SHENG_AUDIO_RING_FRAMES), src[2 * i] * g, src[2 * i + 1] * g);
        }
        atomicMaxU64(&gDpCtl->dp_out_written, t);
        __atomic_store_n(&gDpCtl->dp_out_written_host, host, __ATOMIC_RELEASE);
    } else if (op == kAudioServerPlugInIOOperationWriteMix && stream == kHphOutStream && gHphOut && gHphCtl) {
        __atomic_fetch_add(&gHphCtl->hph_writes, 1u, __ATOMIC_RELAXED);
        const Float32 *src = main;
        uint64_t t = (uint64_t)info->mOutputTime.mSampleTime;
        const Float32 g = gHphMuted ? 0.0f : gainFor(gHphVolume);
        Float32 peak = 0;
        for (UInt32 i = 0; i < 2 * frames; ++i) { const Float32 v = fabsf(src[i]); if (v > peak) peak = v; }
        const UInt32 p = (UInt32)(fminf(peak, 1.0f) * 32767.0f);
        if (p > gHphCtl->hph_mix_peak) gHphCtl->hph_mix_peak = p;
        for (UInt32 i = 0; i < frames; ++i, ++t) {
            mixStereoAtomic(gHphOut + 2 * (t % SHENG_AUDIO_RING_FRAMES), src[2 * i] * g, src[2 * i + 1] * g);
        }
        atomicMaxU64(&gHphCtl->hph_out_written, t);
        __atomic_store_n(&gHphCtl->hph_out_written_host, host, __ATOMIC_RELEASE);
    } else if (op == kAudioServerPlugInIOOperationReadInput && stream == kInStream) {
        Float32 *dst = main;
        // A new stream starts at sample zero. Never expose an old session,
        // unwritten frames, or samples that have already wrapped in the ring.
        const UInt32 ch = kMicChannels;
        const uint32_t generation = __atomic_load_n(&gControl->in_seq, __ATOMIC_ACQUIRE);
        const OpdCapture *history = opdCapture(gControl);
        const uint32_t epoch = __atomic_load_n(&history->seq, __ATOMIC_ACQUIRE);
        const uint64_t written = __atomic_load_n(&gControl->in_written, __ATOMIC_ACQUIRE);
        uint64_t oldest = opdOldest(history, written);
        const double sample = info->mInputTime.mSampleTime;
        if (!gIn || (generation & 3u) || !(__atomic_load_n(&gControl->state, __ATOMIC_ACQUIRE) & ShengAudioInputRunning) ||
            !(sample >= 0 && sample < 0x1p63)) {
            if(R2_AUDIO_LOG) ++r3Invalid;
            memset(dst, 0, (size_t)frames * ch * sizeof(*dst));
            return 0;
        }
        const int32_t behind = (int32_t)(nowFrames - (int64_t)sample);
        if (!diag->behind_max || behind < diag->behind_min) diag->behind_min = behind;
        if (behind > diag->behind_max) diag->behind_max = behind;
        const uint64_t first = __atomic_load_n(&history->first, __ATOMIC_RELAXED);
        const uint32_t count = __atomic_load_n(&history->count, __ATOMIC_RELAXED);
        const uint32_t head = __atomic_load_n(&history->oldest, __ATOMIC_RELAXED);
        if ((epoch & 1u) || count > OPD_GAP_SLOTS || head >= OPD_GAP_SLOTS) {
            if (R2_AUDIO_LOG) ++r3Invalid;
            memset(dst, 0, (size_t)frames * ch * sizeof(*dst));
            return 0;
        }
        const uint64_t request = (uint64_t)sample;
        const uint64_t finish = request + frames; // sample < 2^63 and frames is UInt32
        const UInt32 map = atomic_load_explicit(&gMicMap, memory_order_acquire);
        uint32_t valid, missing;
        for (unsigned attempt=0;;++attempt) {
            uint32_t left = count, slot = head;
            valid = missing = 0;
            for (uint64_t t = request; t < finish; ++t) {
                while (left && t >= __atomic_load_n(&history->gap[slot].end, __ATOMIC_RELAXED)) {
                    slot = (slot + 1u) % OPD_GAP_SLOTS;
                    --left;
                }
                bool present = t >= oldest && t < written;
                if (present && (t < first ||
                    (left && t >= __atomic_load_n(&history->gap[slot].begin, __ATOMIC_RELAXED)))) {
                    present = false;
                    ++missing;
                }
                valid += present;
                const uint64_t idx = (t % SHENG_AUDIO_RING_FRAMES) * PAD_AUDIO_IN_CHANNELS;
                for (unsigned n=0; n<kMicChannels; ++n)
                    dst[kMicChannels*(t-request)+n] = present ?
                        __atomic_load_n(&gIn[idx + ((map >> (2*n)) & 1u)], __ATOMIC_RELAXED) / 32768.0f : 0.0f;
            }
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            const uint64_t latest = __atomic_load_n(&gControl->in_written, __ATOMIC_ACQUIRE);
            const uint64_t floor = opdOldest(history, latest);
            const uint64_t begin = request > oldest ? request : oldest;
            if (epoch == __atomic_load_n(&history->seq, __ATOMIC_ACQUIRE) &&
                latest >= written && generation == __atomic_load_n(&gControl->in_seq, __ATOMIC_ACQUIRE) &&
                (__atomic_load_n(&gControl->state, __ATOMIC_ACQUIRE) & ShengAudioInputRunning)) {
                if (!valid || floor <= begin) break;
                // A concurrent reservation retired part of this block.
                // Retry once with the new floor, preserving its valid suffix.
                if (!attempt) { oldest = floor; continue; }
            }
            memset(dst, 0, (size_t)frames * ch * sizeof(*dst));
            if (R2_AUDIO_LOG) ++r3Invalid;
            return 0;
        }
        if (request < oldest || finish > written || missing)
            __atomic_fetch_add(&diag->in_misses, 1u, __ATOMIC_RELAXED);
        if (R2_AUDIO_LOG) {
            if (request < oldest) ++r3Stale;
            if (finish > written) ++r3Early;
            if (missing) atomic_fetch_add_explicit(&r4GapFrames, missing, memory_order_relaxed);
            atomic_fetch_add_explicit(&r3Valid, valid, memory_order_relaxed);
            if (valid) opdCollectSignals(generation, dst, frames);
        }
    }
    return 0;
}

static OSStatus EndIOOperation(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client, UInt32 op, UInt32 frames, const AudioServerPlugInIOCycleInfo *info) {
    (void)d; (void)o; (void)client; (void)op; (void)frames; (void)info; return 0;
}

static AudioServerPlugInDriverInterface gInterface = {
    NULL, QueryInterface, AddRef, Release, Initialize, CreateDevice, DestroyDevice, AddDeviceClient, RemoveDeviceClient,
    PerformDeviceConfigurationChange, AbortDeviceConfigurationChange, HasProperty, IsPropertySettable, GetPropertyDataSize,
    GetPropertyData, SetPropertyData, StartIO, StopIO, GetZeroTimeStamp, WillDoIOOperation, BeginIOOperation, DoIOOperation, EndIOOperation
};
static AudioServerPlugInDriverInterface *gInterfacePtr = &gInterface;

static HRESULT QueryInterface(void *self, REFIID uuid, LPVOID *out) {
    CFUUIDRef requested = CFUUIDCreateFromUUIDBytes(NULL, uuid);
    HRESULT r = E_NOINTERFACE;
    if (CFEqual(requested, IUnknownUUID) || CFEqual(requested, kAudioServerPlugInDriverInterfaceUUID)) {
        AddRef(self);
        *out = &gInterfacePtr;
        r = S_OK;
    }
    CFRelease(requested);
    return r;
}


// 24A446 VirtualAudio caches its routing profile on first use. Install the
// board's AcousticID profile during HAL creation, before device activation.
// The suite is private to this driver. Only this process attaches it to VA.
#include <stdlib.h>
#include <stdio.h>
#include <sys/stat.h>
#include <errno.h>

#define OPD_TUNINGS "/System/Library/Audio/Plug-Ins/HAL/ShengAudio.driver/Tunings"
#define OPD_OLD_FOLDER "../../.." OPD_TUNINGS
#define OPD_CONFIG "/VAD/graph_configurations.plist"
#define OPD_VAD "/Library/Audio/Tunings/AID2029/VAD/"

// A missing file, different inode or denied access is a permanent failure.
static int opdFileError(void) {
    int error = errno;
    return (error == EINTR || error == EAGAIN || error == ENOMEM) ? -6 : -1;
}

// VirtualAudio reads this key via CFPreferencesCopyValue (exact domain),
// unlike the product key below. Never assume a suite affects this path.
static int opdConfig(CFStringRef app) {
    CFStringRef key = CFSTR("AcousticIDFolder");
    CFTypeRef path = CFPreferencesCopyValue(key, app,
        kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    CFTypeRef effective = CFPreferencesCopyAppValue(key, app);
    const char *file = NULL;
    int route = 1;
    if (!path && !effective) {
        file = OPD_VAD "graph_configurations.plist";
    } else if (path && effective && CFEqual(path, effective)) {
        if (CFEqual(path, CFSTR(OPD_OLD_FOLDER))) {
            file = "/Library/Audio/Tunings/" OPD_OLD_FOLDER OPD_CONFIG;
            route = 2;
        } else if (CFEqual(path, CFSTR(OPD_TUNINGS))) {
            file = OPD_TUNINGS OPD_CONFIG;
            route = 3;
        }
    }
    if (effective) CFRelease(effective);
    if (path) CFRelease(path);
    if (!file) return -3;

    // Verify the file opened on the actual preference path is our stereo
    // configuration. A stock 2->8 speaker chain is unsuitable for this HAL.
    struct stat expected, actual;
    if (stat(OPD_TUNINGS OPD_CONFIG, &expected)) return opdFileError();
    if (!S_ISREG(expected.st_mode)) return -1;
    // Match the 24A446 configuration reader's fopen(path, "rb") exactly.
    FILE *input = fopen(file, "rb");
    if (!input) return opdFileError();
    if (fstat(fileno(input), &actual)) route = opdFileError();
    else if (actual.st_dev != expected.st_dev || actual.st_ino != expected.st_ino ||
             actual.st_size != expected.st_size) route = -1;
    fclose(input);
    return route;
}

static int opdAttachRoute(void) {
    const char *host = getprogname();
    if (!host || strcmp(host, "audiomxd")) return 0;
    static const char *const files[] = {
        OPD_TUNINGS "/VAD/speaker_general.dspg", OPD_TUNINGS "/VAD/speaker_raw.dspg",
        OPD_VAD "top_mic_general.dspg", OPD_VAD "top_mic_general.austrip",
        OPD_VAD "top_mic_general.propstrip",
        OPD_VAD "beam_mic_general.dspg", OPD_VAD "beam_mic_general.austrip",
        OPD_VAD "beam_mic_general.propstrip"
    };
    for (size_t i = 0; i < sizeof(files)/sizeof(files[0]); ++i)
        if (access(files[i], R_OK)) return opdFileError();

    CFStringRef app = CFSTR("com.apple.audio.virtualaudio");
    CFStringRef suite = CFSTR("org.unixnu.sheng.audio.opd2404.24A446.r4");
    int route = opdConfig(app);
    if (route < 0) return route;
    CFStringRef product = CFSTR("ProductIDOverride");
    const int acousticID = 2029;
    CFTypeRef current = CFPreferencesCopyAppValue(product, app);
    if (current) {
        Boolean valid = false;
        CFIndex effective = CFPreferencesGetAppIntegerValue(product, app, &valid);
        CFRelease(current);
        return valid && effective == acousticID ? route : -3;
    }
    CFNumberRef number = CFNumberCreate(NULL, kCFNumberIntType, &acousticID);
    if (!number) return -2;
    const void *keys[] = {product};
    const void *values[] = {number};
    CFDictionaryRef profile = CFDictionaryCreate(NULL, keys, values, 1,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFRelease(number);
    if (!profile) return -2;

    int status = -4;
    // Never attach a different or partially populated preference set.
    CFDictionaryRef prior = CFPreferencesCopyMultiple(NULL, suite,
        kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    if (prior && (CFDictionaryGetCount(prior) == 0 || CFEqual(prior, profile))) {
        if (!CFDictionaryGetCount(prior))
            CFPreferencesSetMultiple(profile, NULL, suite,
                kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
        CFPreferencesAddSuitePreferencesToApp(app, suite);
        Boolean valid = false;
        CFIndex effective = CFPreferencesGetAppIntegerValue(product, app, &valid);
        if (valid && effective == acousticID && opdConfig(app) == route) {
            status = route;
        } else {
            CFPreferencesRemoveSuitePreferencesFromApp(app, suite);
            status = -5;
        }
    }
    if (prior) CFRelease(prior);
    CFRelease(profile);
    return status;
}

static int opdReportRoute(void) {
    int status = opdAttachRoute();
    if (R2_AUDIO_LOG && status)
        os_log(OS_LOG_DEFAULT, "[UniXNU-FIX][Stage-R4][Mic] route=%{public}d", status);
    return status;
}

static pthread_once_t opdFactory = PTHREAD_ONCE_INIT;
static int opdFirstRoute;
static void opdFactoryOnce(void) {
    opdFirstRoute = opdReportRoute();
    if (!gHostTicksPerFrame) {
        mach_timebase_info_data_t tb;
        mach_timebase_info(&tb);
        gHostTicksPerFrame = 1e9 / kRate * tb.denom / tb.numer;
    }
}

static void opdInitOnce(void) {
    // Synchronize with the factory even when Initialize runs on another
    // thread. Only -2 and -6 can be transient before any preference write.
    // An attachment/readback failure (-5) must not trigger another write.
    pthread_once(&opdFactory, opdFactoryOnce);
    if (opdFirstRoute == -2 || opdFirstRoute == -6) (void)opdReportRoute();
}

__attribute__((visibility("default"))) void *ShengAudio_Create(CFAllocatorRef allocator, CFUUIDRef type) {
    (void)allocator;
    if (!CFEqual(type, kAudioServerPlugInTypeUUID)) return NULL;
    pthread_once(&opdFactory, opdFactoryOnce);
    return &gInterfacePtr;
}
