import os
#!/usr/bin/env python3
"""Host-only checks on the actual OPD2404 board source and packed 22G100 boot."""
import hashlib
import importlib.util
import json
from pathlib import Path
import struct
import subprocess as sp
import sys
import tempfile
import tomllib

if not __debug__:
    raise SystemExit("Do not run the assertion suite with -O")

device = Path(__file__).resolve().parents[1]
root = device.parents[1]
d = root / 'drivers/opd2404-src'
base = root / 'build/release-22G100'
out = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else root / 'build/investigate-007'
board = out / 'work/tree/build/native-legacy-display'
scripts = root / 'upstream/UniXNU/scripts'
wifi, bl, mic, hid = [(d / f).read_text() for f in ('WifiNet.cpp','PadBacklightService.cpp','PadAudio.cpp','NativeHidInput.cpp')]
cpu = (board / 'PadCpuFreq.cpp').read_text()
clock = (device / 'package/BoardClock.cpp').read_text()

def fragment(src, start, end):
    lo = src.index(start)
    return src[lo:src.index(end, lo + len(start))]

def host(hal):
    return r"""
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <cerrno>
#include <cstdio>
#include <initializer_list>
#include <map>
#include <string>
#include <deque>
#include "BoardClock.h"
namespace radio {
using user_addr_t = uintptr_t;
struct apple80211req { uint32_t req_len; uintptr_t req_data; bool req_kernel; };
static bool fault, gUserJoin, gLinkSuppressed, gJoinPending, gKeyed, gPower=true;
static unsigned peerPhy, tries, payload, gAssocRequestBytes;
static int gAssocResult;
enum {kEvAssocDone=9};
enum {NW_STA_IDLE, NW_STA_AUTH, NW_STA_UP};
struct nw_wifi_status { int state; unsigned char bssid[6]; } currentLink{};
int copyin(uintptr_t a,void *b,size_t n){if(fault)return EFAULT;memcpy(b,(const void*)a,n);return 0;}
void log(int,const char*,...){}
void nw_wifi_status_get(nw_wifi_status *s){*s=currentLink;}
void sheng_wifi_wake(){}
int drain_disconnect(){return 0;}
int nw_wifi_connect(const uint8_t *name, unsigned n, const uint8_t *addr, const char *pass, unsigned len){
  ++tries; assert(n==3 && !memcmp(name,"lab",3) && addr && addr[0]==2);
  assert((!len && !pass) || (len==8 && pass && !memcmp(pass,"testonly",8)) || (len==64 && pass)); return 0;
}
void post_event(unsigned type, const void *bytes, size_t size){
  assert(type==9);payload=size;
  if(size==460) {
    const uint8_t *p=(const uint8_t*)bytes;
    assert(p && p[16]==(gAssocResult==1?2:0));
    uint32_t reason=1;memcpy(&reason,p+456,4);assert(reason==0);
  }
}
""" + fragment(wifi,'enum { kAssocPending','using channel') + fragment(wifi,'struct assoc_parameters {','struct link_event') + fragment(wifi,'int copy_in(','unsigned gResultsShown;') + fragment(wifi,'void post_association_result()','void disconnect_user()') + """
int join(apple80211req &rq) """ + fragment(wifi,'case kAssociate: {','case kDisassociate:').split(':',1)[1] + r"""
void check(){
  for(unsigned bytes:{592u,656u,900u})for(bool kernel:{false,true}){
    uint8_t packet[900]={};unsigned start=bytes==592?12:16;
    auto put=[&](unsigned off,uint32_t x){memcpy(packet+off,&x,4);};
    put(0,1);put(start,3);memcpy(packet+start+4,"lab",3);packet[start+36]=2;
    put(start+44,1);put(start+48,8);put(start+52,10);memcpy(packet+start+60,"testonly",8);
    apple80211req rq{bytes,reinterpret_cast<uintptr_t>(packet),kernel};
    currentLink={};assert(!join(rq)&&gJoinPending&&gKeyed);
    currentLink={NW_STA_UP,{2,1,2,3,4,5}};gAssocResult=kAssocOk;post_association_result();
    assert(payload==(bytes==900?460u:bytes==656?548u:0u));
    currentLink={};gAssocResult=kAssocFailed;post_association_result();
    put(start+48,32);put(start+52,6);assert(!join(rq));
    put(start+48,0);put(start+52,0);assert(!join(rq) && !gKeyed);
    unsigned prev=tries;
    put(start+48,8);put(start+52,99);assert(join(rq)==EINVAL);
    put(start+52,10);put(start+48,65);assert(join(rq)==EINVAL);
    put(start+48,8);put(start,33);assert(join(rq)==EINVAL);put(start,3);
    put(0,2);assert(join(rq)==EINVAL);put(0,1);
    if(!kernel){fault=true;assert(join(rq)==EFAULT);fault=false;}
    for(unsigned bad:{0u,136u,140u,591u,593u,655u,657u,899u,901u}){rq.req_len=bad;assert(join(rq)==EINVAL);}
    rq.req_len=bytes;rq.req_data=0;assert(join(rq)==EINVAL && tries==prev);
  }
  assert(tries==18);
}
}
""" + fragment(bl,'constexpr uint32_t kMinNits', 'volatile uint64_t gRequest') + fragment(bl,'uint32_t levelForNits(', 'uint32_t nitsForLevel(') + fragment(hid,'namespace CaiMotion {','static const unsigned char accelDescriptor') + fragment(clock,'bool calibratedTime(', '// The time for the kernel') + r"""

// Small in-memory IOKit stand-ins, exercising the real producer and parser.
namespace brightness {
struct Object {virtual ~Object() = default;};
struct OSNumber: Object {
    uint64_t v;
    static OSNumber* withNumber(uint64_t v,unsigned) {
        static std::deque<OSNumber> pool;
        pool.emplace_back();pool.back().v=v;return &pool.back();
    }
    uint32_t unsigned32BitValue(){return uint32_t(v);}
    uint64_t unsigned64BitValue(){return v;}
};
struct OSDictionary: Object {
    std::map<std::string,Object*> kv;
    static OSDictionary* withCapacity(unsigned){
        static std::deque<OSDictionary> pool;
        pool.emplace_back(); return &pool.back();
    }
    Object* getObject(const char *key){return kv[key];}
    bool setObject(const char *key, Object *obj){kv[key]=obj;return true;}
} store;
#define OSDynamicCast(Type,value) dynamic_cast<Type *>(value)
#define OSSafeReleaseNULL(value) ((value)=nullptr)
void setProperty(const char *key,Object *value){store.setObject(key,value);}
void setProperty(const char *key,uint64_t value,unsigned bits){store.setObject(key,OSNumber::withNumber(value,bits));}
""" + fragment(bl,'uint32_t nitsForLevel(', '\n}\n} // namespace') + '}\n' + fragment(bl,'static bool caiBrightness(', '// Keep ownership') + fragment(bl,'void publishLevel(', 'void publishCalibration(') + r"""
void check(){
    for(unsigned hw:{0u,135u,350u,1100u,1919u}){
        publishLevel(hw);
        auto db=dynamic_cast<OSDictionary*>(store.getObject("DisplayBrightness"));
        assert(db && dynamic_cast<OSNumber*>(db->getObject("NitsPhysical")) && dynamic_cast<OSNumber*>(db->getObject("Nits")));
        unsigned level,ms,kind;int32_t raw;
        assert(caiBrightness(&store,level,ms,raw,kind) && kind==1 && level==hw);
        OSDictionary request;
        request.setObject("DisplayBrightness",db);
        assert(caiBrightness(&request,level,ms,raw,kind) && kind==3);
        request.setObject("DisplayBrightness",OSNumber::withNumber(1,32));
        assert(!caiBrightness(&request,level,ms,raw,kind));
        OSDictionary *params=dynamic_cast<OSDictionary*>(store.getObject("IODisplayParameters"));
        auto br=dynamic_cast<OSDictionary*>(params->getObject("brightness"));
        request.setObject("brightness",br->getObject("value"));
        assert(caiBrightness(&request,level,ms,raw,kind) && kind==2 && level==hw);
    }
}
struct OSString: Object {
    std::string val;
    static OSString* withCString(const char* s){
        static std::deque<OSString> pool;
        pool.emplace_back(); pool.back().val=s; return &pool.back();
    }
};
struct OSArray {
    std::deque<OSDictionary*> entries;
    static OSArray* withCapacity(unsigned){static OSArray a; return &a;}
    bool setObject(OSDictionary* d){entries.push_back(d);return true;}
};
static Object yes,*kOSBooleanTrue=&yes;
""" + fragment(hid,'static const unsigned char accelDescriptor','static uint64_t caiSamples') + r"""
struct TestCatalogue {
    bool addDrivers(OSArray* a, bool rescan) {
        assert(!rescan && a->entries.size()==4);
        const unsigned char *reports[]={accelDescriptor,orientDescriptor,gyroDescriptor,magDescriptor};
        const char *names[]={"Accelerometer","Device orientation","Gyro","Compass"};
        for(unsigned i=0;i<4;++i){
            auto *m=a->entries[i];
            auto *p=dynamic_cast<OSDictionary*>(m->getObject("IOPropertyMatch"));
            assert(p && p->getObject("Built-In")==kOSBooleanTrue);
            assert(dynamic_cast<OSString*>(p->getObject("Product"))->val==names[i]);
            assert(dynamic_cast<OSString*>(m->getObject("Transport"))->val=="SPU");
            assert(dynamic_cast<OSString*>(m->getObject("IOClass"))->val=="IOHIDEventDriver");
            assert(dynamic_cast<OSString*>(m->getObject("IOProviderClass"))->val=="IOHIDInterface");
            assert(reports[i][1]==0x20 && reports[i][7]==i+4);
            assert(dynamic_cast<OSNumber*>(m->getObject("PrimaryUsagePage"))->v==reports[i][1]);
            assert(dynamic_cast<OSNumber*>(m->getObject("PrimaryUsage"))->v==reports[i][3]);
        }
        return true;
    }
} catalogue,*gIOCatalogue=&catalogue;
""" + fragment(hid,'static constexpr struct {\n    const char *product;', '\n#endif') + r"""
#undef OSDynamicCast
#undef OSSafeReleaseNULL
}
using Float32=float;
struct Control { uint64_t ticks_per_frame_q32=500ULL<<32; uint64_t out_anchor_host=0; } control;
struct Audio { Control *ctl; uint64_t captureAnchor; } gAudio{&control,2000};
uint64_t clockNow=2000;
uint64_t mach_absolute_time(){return clockNow;}
void absolutetime_to_nanoseconds(uint64_t x,uint64_t *y){*y=x*1000/24;}
constexpr uint64_t kRate=48000;
""" + fragment(mic,'uint64_t framesSinceAt(', '// With timebase-hz=') + fragment(hal,'static const Float32 kMinDb','static OSStatus setProperty(') + r"""
namespace capture {
using UInt32=uint32_t;
constexpr uint32_t SHENG_AUDIO_RING_FRAMES=4, ShengAudioInputRunning=2;
struct Page {uint32_t in_seq=4, state=2;uint64_t in_written=6;} c, *gControl=&c;
struct Diag {int32_t behind_max,behind_min;uint32_t in_misses;} d{}, *diag=&d;
struct Time {double mSampleTime;};
struct Info {Time mInputTime;} i, *info=&i;
static int16_t gIn[8]={1024,2048,3072,4096,5120,6144,7168,8192};
unsigned channels=2;
unsigned inChannels(){return channels;}
int fetch(float* main, unsigned frames, double sampleTime) {
    const int64_t nowFrames=6;
    i.mInputTime.mSampleTime=sampleTime;
""" + fragment(hal,'        Float32 *dst = main;\n        // A new stream','\n    }\n    return 0;') + r"""
    return 0;
}
void check(){
    float dst[12]={};
    fetch(dst,6,1);
    assert(dst[0]==0 && dst[1]==0 && dst[2]==5/32.f && dst[3]==6/32.f);
    assert(dst[6]==1/32.f && dst[9]==4/32.f && dst[10]==0 && dst[11]==0);
    for(double bad:{-1.,__builtin_nan(""),__builtin_inf(),0x1p63}) {
        dst[0]=1; fetch(dst,1,bad);assert(dst[0]==0);
    }
    channels=1; fetch(dst,3,4);assert(dst[0]==1/32.f && dst[1]==2/32.f && dst[2]==0);
    for(unsigned seq:{5u,7u}){ c.in_seq=seq; dst[0]=1; fetch(dst,1,4);assert(dst[0]==0); }
    c.in_seq=8; c.state=0;dst[0]=1;fetch(dst,1,4);assert(dst[0]==0);
}
}
int main(){
  brightness::check();
  assert(brightness::registerBoardSensors());
  puts("PASS all four sensor catalogue entries against descriptors and product names");
  puts("PASS driver DisplayBrightness dictionary, scalar rejection and slider readback using mock IOKit");
  capture::check();
  puts("PASS mono/stereo ring wrap, late/future/invalid samples and pending or stopped input");
  radio::check();
  puts("PASS 592/656/900-byte Wi-Fi requests, invalid layouts, completion events, IOC and kernel copies");
  unsigned last=0;
  for(unsigned s=0;s<=2047;s++){
    unsigned hw=sliderToHardware(s);assert(hw>=last&&hw<=1919);
    assert(sliderToHardware(hardwareToSlider(hw))==hw);last=hw;
  }
  last=0;
  for(int i=0;i<=601*65536;i+=127){unsigned x=levelForNits(i);assert(x>=last&&x<=1919);last=x;}
  assert(last==1919 && sliderToHardware(2047)==1919);
  puts("PASS slider round trip, monotone physical nits and manual ceiling");
  float prev=0;
  for(int i=0;i<=4096;i++){
    float s=i/4096.f;assert(fabs(toScalar(toDb(s))-s)<1e-5f);
    float a=gainFor(s);assert(a>=prev&&a<=1.f);prev=a;
  }
  assert(gainFor(0)==0 && gainFor(1)==1 && toDb(.5f)==-30);
  clockNow+=24000000;assert(captureFramesNow()==48000);
  control.out_anchor_host=clockNow;clockNow+=240000;assert(captureFramesNow()==48480);
  gAudio.captureAnchor=clockNow;assert(captureFramesNow()==0);
  puts("PASS volume, independent 48 kHz capture during playback restart");
  uint64_t now=0;
  assert(calibratedTime(56550794,56530540,1798324491,&now) && now==1798344745);
  assert(!calibratedTime(10,56530540,1798324491,&now));
  assert(!calibratedTime(0xffffffff,56530540,1798324491,&now));
  assert(!calibratedTime(123,0,0,&now));
  for(int axis=0;axis<3;axis++)for(int sign:{-1,1}){
    int32_t v[3]={};v[axis]=9807*sign;
    CaiMotion::Stable stable;
    assert(!stable.next(CaiMotion::pack(v,false,1)));
    unsigned result=stable.next(CaiMotion::pack(v,false,2));assert(result==unsigned((axis==0?3:axis==1?1:5)+(sign<0)));
  }
  uint64_t uiBoostEnd=0,touchBoostHoldAbs=750,uiBoostHoldAbs=400;
  auto tick=[&](uint64_t t,bool touchDelta){
""" + fragment(cpu,'const uint64_t holdUntil =','\n        }') + r"""
  };
  tick(100,true);tick(116,false);assert(uiBoostEnd==850);tick(500,false);assert(uiBoostEnd==900);
  uint64_t coldStart=100,coldSpan=60;
  bool coldBoot=true;
  auto cold=[&](uint64_t t,bool touchDelta){
""" + fragment(cpu,'if (touchDelta || t - coldStart', '\n') + r"""
  };
  cold(159,false);assert(coldBoot);cold(160,false);assert(!coldBoot);
  coldBoot=true;cold(102,true);cold(103,false);assert(!coldBoot);
  puts("PASS cold-start cutoff on time and first touch");
  puts("PASS RTC calibration and rollback rejection, six motion poses, touch boost duration");
}
"""

with tempfile.TemporaryDirectory() as tmp:
    tmp=Path(tmp)
    staged=tmp/'audio.c'
    sp.run(['patch','-s','-F','0','-o',staged,device/'hal/ShengAudioPlugIn.c',device/'hal/opd2404-22G100.patch'],check=True,cwd=tmp)
    src=tmp/'check.cpp'
    src.write_text(host(staged.read_text()))
    sp.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I',device/'package',src,'-o',tmp/'check'],check=True)
    sp.run([tmp/'check'],check=True)


    kits = out / "work/tree/kits"
    runtime = tmp/'runtime'
    sp.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-O1','-fsanitize=address,undefined',
            '-fno-sanitize-recover=all','-I',root/'metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2',
            '-I',d,'-I',kits/'sheng','-I',root/'build/ath12k-awdl-arm64e-ios18.6.2/opd2404/include',
            device/'scripts/check-opd2404-runtime-007.cpp','-o',runtime],check=True)
    sp.run([runtime],check=True)


def digest(path):
    with path.open("rb") as src:
        return hashlib.file_digest(src, "sha256").hexdigest()


def get(directory, name):
    return json.loads((directory / name).read_text())


def mread(directory, name):
    return sp.check_output(["mtype", "-i", directory / "payload.img", "::/EFI/UniXNU/" + name])


def without_seed(blob):
    # Compare serialized ADTs including ordering, padding and lengths, apart
    # from the freshly generated /chosen random seed on each build.
    key = b"random-seed".ljust(32, b"\0")
    assert blob.count(key) == 1
    start = blob.index(key) + len(key)
    size = struct.unpack_from("<I", blob, start)[0] & 0x7fffffff
    assert 0 < size <= 512
    return blob[:start+4] + blob[start+4+size:]


def addon(directory, expected_count=80):
    spec = importlib.util.spec_from_file_location("addon", scripts / "addon-add-dir.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    entries = mod.read(directory / "gpuaddon.bin")
    index = {name:(mode, body) for name, mode, body in entries}
    assert len(index) == len(entries)
    if expected_count is not None:
        assert len(index) == expected_count
    return index


def check_image():
    assert out != base
    assert digest(base / "boot.img") == "0921175cc31723be67fd08b19552ac16fdb582483996fdbc42163a57f21aa26f"
    for folder in [base, out]:
        entries = (folder / "SHA256SUMS").read_text().splitlines()
        assert len(entries) == 10
        for line in entries:
            sha, name = line.split()
            assert digest(folder / name) == sha, name
        assert get(folder,"boot.json")["image_sha256"] == digest(folder / "boot.img")
    old, new = [get(folder,"kernel.json") for folder in (base,out)]
    for key in ("closure","personalities_dropped","reference_sha256","missing","stubbed","early_security_init","matcher_signature"):
        assert old[key] == new[key], key
    assert len(new["closure"]) == 58
    assert new["candidate_sha256"] == digest(out / "kernel.macho")
    assert new["inputs"]["native_sha256"] == digest(out / "work/mach.development.bcm2837.unstripped")
    print("PASS both manifests and kernel closure (inherited missing and stubbed references unchanged)")
    props = get(out,"payload.json")
    old_adt, new_adt = [mread(folder,"Payloads/kernel.macho.adt") for folder in (base,out)]
    if '--j720-services' in sys.argv[2:]:
        from opd2404_product import expected_adt
        old_adt = expected_adt(
            old_adt,
            board_identity='--opd-board-identity' in sys.argv[2:],
            j522_product_id='--j522-product-id' in sys.argv[2:],
        )
    if '--j720-platform-name' in sys.argv[2:]:
        from opd2404_product import walk
        _, end, count, children, props0 = dict(walk(old_adt))['']
        assert 'platform-name' not in props0
        # The sole new root attribute follows regulatory-model-number.
        # Compare the complete serialized tree, including padding and order.
        field = struct.pack('<32sI8s', b'platform-name', 6, b't8132\0')
        old_adt = struct.pack('<II', count + 1, children) + old_adt[8:end] + field + old_adt[end:]
        assert dict(walk(new_adt))['/chosen'][-1]['chip-id'] == struct.pack('<I',0x8132)
    assert without_seed(old_adt) == without_seed(new_adt)
    assert b'iPad16,5\x00' in new_adt and props["display_rotation"] == 270
    assert props["adt_sha256"] == hashlib.sha256(new_adt).hexdigest()
    cfgs = [tomllib.loads(mread(folder,"unixnu.toml").decode()) for folder in (base,out)]
    args = []
    for cfg in cfgs:
        assert cfg["boot"]["default"] == "xnu"
        args.append(next(x for x in cfg["entry"] if x["id"] == "xnu")["args"])
    extra = ["data-first=1","rtc-ref=56550794","rtc-utc=1798344745"]
    if '--opd-board-identity' in sys.argv[2:]:
        ref = get(out, "clock.json")
        assert 0 < ref["counter"] < ref["utc"] <= ref["floor"]
        extra = ["data-first=1",f"rtc-ref={ref['counter']}",f"rtc-utc={ref['utc']}"]
    appsync_021 = '--appsync-021' in sys.argv[2:]
    expected_args = args[0].split() + extra
    if appsync_021:
        expected_args = ['usb-sdp-ma=3000' if x == 'usb-sdp-ma=2500' else x for x in expected_args]
    assert sorted(expected_args) == sorted(args[1].split())
    install=next(x for x in cfgs[1]['entry'] if x['id']=='install')
    assert sorted(install['args'].split())==sorted(expected_args)
    assert all(len((install['args']+' '+x).encode())<=1000 for x in install['confirm_args'])
    assert args[1] == props["kernel_args"] and len(args[1].encode()) <= 1000
    assert "data-reset" not in args[1] and "data-persist=2" in args[1].split()
    for name in ("data-22G100.dbr","root.header","system-22G100.json"):
        assert digest(base / name) == digest(out / name), name
    assert digest(out / "data-22G100.dbr") == props["data_ramdisk_sha256"]
    assert hashlib.sha256(mread(out,"Payloads/scratch-data.img")).hexdigest() == props["data_ramdisk_sha256"]
    body = mread(out,"Payloads/kernel.macho")
    for marker in (b"opd2404-iris33=1 vt-paravirt=1",b"cai-motion: catalogue=",b"cai-awdl-flow:",b"cai-video:",b"com.unixnu.videoencoder.iris.hevc",b"ready up=%u rc=%d count=%u",b"cai-mic:",b"cai-clock:",b"cai-motion:",b"new-backlight-architecture",b"NativeUfs: writable disk0"):
        assert marker in body, marker
    assert hashlib.sha256(body).hexdigest() == props["payload_kernel_sha256"]
    print("PASS actual ADT except seed, default arguments, diagnostics, Data seed and system metadata")
    before = addon(base, 80)
    after = addon(out, None if appsync_021 else 80)

    hal = "board-audio/ShengAudio.driver/ShengAudio"
    metal = "addons/NativeAdrenoMetal.bundle/NativeAdrenoMetal"
    firmware = "firmware/qcom/sm8650/caihong/vpu33_4v.mbn"
    if appsync_021:
        added_keys = set(after.keys()) - set(before.keys())
        assert added_keys and all(k.startswith("appsync/") for k in added_keys), added_keys
        assert set(before.keys()).issubset(after.keys())
        assert {n for n in before if before[n] != after[n]} == {hal, metal}
    else:
        assert before.keys()==after.keys() and {n for n in after if before[n]!=after[n]} == {hal,metal}
    assert hashlib.sha256(after[firmware][1]).hexdigest()=="bfedc3257f5e4ebbfd656f3baa0c8b170415e735fdfc540cdd191889aa924e4e"
    assert b"stitch-arg class=" in after[metal][1]
    hashes = []
    for key, plugin in [(hal,out/"hal/ShengAudio.driver"), (metal,out/"work/metal/out/NativeAdrenoMetal.bundle")]:
        assert before[key][0] == after[key][0] == 0o755
        sp.run(["codesign","--verify","--strict",plugin],check=True)
        output = sp.check_output(["codesign","-dvvv",plugin],stderr=sp.STDOUT,text=True)
        cdhash, = (bytes.fromhex(x[7:]) for x in output.splitlines() if x.startswith("CDHash="))
        hashes.append(cdhash)
        binary=plugin/Path(key).name
        assert after[key][1] == binary.read_bytes()
        assert "minos 18.6" in sp.check_output(["otool","-l",binary],text=True)
    if appsync_021:
        rep = json.loads((root / "build/appsync-22G100/report.json").read_text())
        for h in rep["cdhashes"]:
            hashes.append(bytes.fromhex(h))
    assert mread(out,"Payloads/kernel.macho.gpuaddon") == (out/"gpuaddon.bin").read_bytes()
    def modules(blob):
        count,=struct.unpack_from("<I",blob)
        offsets=list(struct.unpack_from(f"<{count}I",blob,4))+[len(blob)]
        assert offsets[0]==(1+count)*4
        return [blob[a:b] for a,b in zip(offsets,offsets[1:])]
    tc=mread(out,"Payloads/kernel.macho.trustcache")
    assert tc==(out/"trustcache.bundle").read_bytes()
    mods=modules(tc)
    assert len(mods)==5 and mods[:-1]==modules((base/"trustcache.bundle").read_bytes())
    assert struct.unpack_from("<I16xI",mods[-1])==(2,len(hashes))
    assert mods[-1][24:]==b"".join(h+bytes((2,0,0,0)) for h in sorted(hashes))
    syms=sp.check_output(["xcrun","nm","-m",out/"work/mach.development.bcm2837.unstripped"],text=True)
    for sym in ("_opd2404_iris33_start","_vt_paravirt_attach","_cai_iris_prepare_notes","_sheng_video_probe"):
        assert any(x.endswith(" external "+sym) and "weak" not in x and "__text)" in x for x in syms.splitlines()),sym
    print("PASS linked media functions, Iris firmware, 80 files and both signed 18.6 drivers in FAT")
    print("PASS four original modules unchanged, only the two local driver signatures added")
    camera = board / "camera-compile-only/PadCamera.o"
    assert camera.stat().st_size > 0 and "_opd2404_camera_start" not in syms
    assert "_opd2404_uvc_start" in sp.check_output(["xcrun","nm","-u",camera],text=True)
    print("PASS isolated camera compile, incompatible virtual USB bridge excluded")


check_image()
sp.run([sys.executable,'-B',device/'scripts/check-opd2404-iris-007.py',out],check=True)
