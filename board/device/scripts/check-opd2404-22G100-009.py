#!/usr/bin/env python3
"""Exercise the actual J720 HAL callbacks and check the OPD2404 service profile."""
import sys
from pathlib import Path
import tempfile
import subprocess as sp

if not __debug__:
    raise SystemExit("Assertions required")
device = Path(__file__).resolve().parents[1]
root = device.parents[1]
out = Path(sys.argv[1]).resolve() if len(sys.argv)>1 and not sys.argv[1].startswith('--') else None
mic015 = '--mic-015' in sys.argv
selector = '--mic-control' in sys.argv or mic015
with tempfile.TemporaryDirectory() as directory:
    work = Path(directory)
    src = device/'hal/ShengAudioPlugIn.c'
    patches = ['opd2404-22G100.patch','opd2404-22G100-j720.patch']
    if selector:
        patches.append('opd2404-22G100-source.patch')
    if mic015:
        patches.append('opd2404-22G100-mic015.patch')
    for filename in patches:
        dest = work/(filename+'.c')
        sp.run(['patch','-s','-F','0','-o',dest,src,device/'hal'/filename],check=True,cwd=work)
        src = dest
    harness = work/'test.c'
    harness.write_text('#include "'+src.name+'"\n'+r"""
#include <assert.h>
static unsigned updates;
#if TEST_MIC_015
static void checkMicActivationReads(void) {
    const UInt32 queries[][3] = {
        {kMicSource,kAudioSelectorControlPropertyCurrentItem,'glob'},
        {kMicSource,kAudioSelectorControlPropertyAvailableItems,'glob'},
        {kMicDevice,'ssrc','inpt'}, {kMicDevice,'ssc#','inpt'}
    };
    for (unsigned row=0;row<4;row++) {
        const AudioObjectID device=queries[row][0];
        AudioObjectPropertyAddress a={queries[row][1],queries[row][2],0};
        UInt32 full=0,bytes=0;
        assert(!GetPropertyDataSize(NULL,device,0,&a,0,NULL,&full) && full==sizeof kSources);
        for(UInt32 capacity=0;capacity<=20;++capacity) {
            UInt8 output[21]; memset(output,0xff,sizeof output);
            bytes=99;
            OSStatus err=GetPropertyData(NULL,device,0,&a,0,NULL,capacity,&bytes,output);
            assert(err==(capacity<4 ? kAudioHardwareBadPropertySizeError : 0));
            assert(bytes==(capacity<full ? capacity-(capacity%4u) : full));
            assert(!memcmp(output,kSources,bytes));
            for(unsigned i=bytes;i<sizeof output;++i)assert(output[i]==0xff);
        }
        assert(!GetPropertyDataSize(NULL,device,0,&a,0,NULL,&full) && full==sizeof kSources);
    }
    assert(!updates && !gMicIoUsers);
    puts("PASS 015 activation probe and whole-item prefixes on selector and device, sizes 0-20");
}
#endif
#if TEST_MIC_CONTROL
static unsigned sourceUpdates;
static void checkMicDiscoveryAndFormats(void) {
    AudioObjectPropertyAddress a={kAudioObjectPropertyOwnedObjects,'glob',0};
    const AudioClassID classes[]={kAudioDataSourceControlClassID,kAudioSelectorControlClassID,
        kAudioControlClassID,kAudioStreamClassID,kAudioMuteControlClassID,kAudioObjectClassID};
    UInt32 bytes=0, ids[2]={0};
    for(unsigned i=0;i<6;++i) {
        const UInt32 wanted=i==4 ? 0u : i==5 ? 8u : 4u;
        assert(!GetPropertyDataSize(NULL,kMicDevice,0,&a,4,&classes[i],&bytes) && bytes==wanted);
        assert(!GetPropertyData(NULL,kMicDevice,0,&a,4,&classes[i],sizeof ids,&bytes,ids));
        assert(bytes==wanted && (!bytes || ids[0]==(i<3 ? kMicSource : kInStream)));
        if (wanted==8) assert(ids[1]==kMicSource);
    }
    assert(!GetPropertyData(NULL,kMicDevice,0,&a,12,classes,sizeof ids,&bytes,ids));
    assert(bytes==4 && ids[0]==kMicSource);
    assert(!GetPropertyData(NULL,kMicDevice,0,&a,8,classes+2,sizeof ids,&bytes,ids));
    assert(bytes==8 && ids[0]==kInStream && ids[1]==kMicSource);
    assert(GetPropertyDataSize(NULL,kMicDevice,0,&a,3,classes,&bytes)==kAudioHardwareBadPropertySizeError);
    assert(GetPropertyDataSize(NULL,kMicDevice,0,&a,4,NULL,&bytes)==kAudioHardwareBadPropertySizeError);
    a.mSelector=kAudioSelectorControlPropertyItemKind;
    assert(GetPropertyDataSize(NULL,kMicSource,0,&a,4,kSources,&bytes)==kAudioHardwareUnknownPropertyError);
    a.mSelector=kAudioDevicePropertyNominalSampleRate;
    Float64 rate=0;
    assert(!GetPropertyData(NULL,kMicDevice,0,&a,0,NULL,sizeof rate,&bytes,&rate) && rate==48000);
    assert(!SetPropertyData(NULL,kMicDevice,0,&a,0,NULL,sizeof rate,&rate));
    a.mSelector=kAudioDevicePropertyAvailableNominalSampleRates;
    AudioValueRange range={0};
    assert(!GetPropertyData(NULL,kMicDevice,0,&a,0,NULL,sizeof range,&bytes,&range));
    assert(range.mMinimum==rate && range.mMaximum==rate);
    for (unsigned virtual=0;virtual<2;virtual++) {
        AudioStreamBasicDescription f={0};
        a.mSelector=virtual?kAudioStreamPropertyVirtualFormat:kAudioStreamPropertyPhysicalFormat;
        assert(!GetPropertyData(NULL,kInStream,0,&a,0,NULL,sizeof f,&bytes,&f));
        assert(f.mSampleRate==rate && f.mChannelsPerFrame==4 && f.mBytesPerFrame==16 &&
               f.mFormatID==kAudioFormatLinearPCM && (f.mFormatFlags & kAudioFormatFlagIsFloat));
        assert(!SetPropertyData(NULL,kInStream,0,&a,0,NULL,sizeof f,&f));
        assert(SetPropertyData(NULL,kInStream,0,&a,0,NULL,sizeof f,NULL)==kAudioHardwareBadPropertySizeError);
        assert(SetPropertyData(NULL,kInStream,0,&a,0,NULL,sizeof f-1,&f)==kAudioHardwareBadPropertySizeError);
        for (unsigned test=0;test<10;++test) {
            AudioStreamBasicDescription req=f;
            switch (test) {
            case 0: req.mSampleRate=0; break;
            case 1: req.mFormatID=kAudioFormatMPEG4AAC; break;
            case 2: req.mBytesPerFrame=0; break;
            case 3: req.mBytesPerPacket=4; break;
            case 4: req.mFramesPerPacket=2; break;
            case 5: req.mBitsPerChannel=16; break;
            case 6: req.mChannelsPerFrame=2; break;
            case 7: req.mFormatFlags|=kAudioFormatFlagIsNonInterleaved; break;
            case 8: req.mFormatFlags^=kAudioFormatFlagIsFloat; break;
            case 9: req.mFormatFlags^=kAudioFormatFlagIsPacked; break;
            }
            assert(SetPropertyData(NULL,kInStream,0,&a,0,NULL,sizeof req,&req)==
                   (test==9?0:kAudioDeviceUnsupportedFormatError));
        }
    }
    puts("PASS microphone class-qualified lookup, selector errors and 48 kHz physical/virtual PCM");
}
static void checkSourceControl(void) {
    UInt32 bytes=0, ids[4]={0}, control=0;
    AudioObjectPropertyAddress a={kAudioObjectPropertyControlList,'glob',0};
    assert(!GetPropertyData(NULL,kMicDevice,0,&a,0,NULL,sizeof ids,&bytes,ids));
    assert(bytes==4 && ids[0]==kMicSource);
    control=ids[0];
    a.mScope='outp';
    assert(!GetPropertyDataSize(NULL,kMicDevice,0,&a,0,NULL,&bytes) && !bytes);
    a.mScope='inpt';a.mSelector=kAudioDevicePropertyStreams;
    assert(!GetPropertyData(NULL,kMicDevice,0,&a,0,NULL,sizeof ids,&bytes,ids));
    assert(bytes==4 && ids[0]==kInStream);
    a.mSelector=kAudioObjectPropertyOwnedObjects;
    assert(!GetPropertyData(NULL,kMicDevice,0,&a,0,NULL,sizeof ids,&bytes,ids));
    assert(bytes==8 && ids[0]==kInStream && ids[1]==control);
    a.mScope='glob';
    const UInt32 properties[][2]={
        {kAudioObjectPropertyClass,kAudioDataSourceControlClassID},
        {kAudioObjectPropertyBaseClass,kAudioSelectorControlClassID},
        {kAudioObjectPropertyOwner,kMicDevice},
        {kAudioControlPropertyScope,kAudioObjectPropertyScopeInput},
        {kAudioControlPropertyElement,kAudioObjectPropertyElementMain}};
    for (unsigned i=0;i<5;i++) {
        a.mSelector=properties[i][0];
        assert(!GetPropertyData(NULL,control,0,&a,0,NULL,4,&bytes,ids));
        assert(bytes==4 && ids[0]==properties[i][1]);
    }
    a.mSelector=kAudioSelectorControlPropertyAvailableItems;
    Boolean can=1;
    assert(!IsPropertySettable(NULL,control,0,&a,&can)&&!can);
    assert(!GetPropertyData(NULL,control,0,&a,0,NULL,sizeof ids,&bytes,ids));
    assert(bytes==sizeof ids && !memcmp(ids,kSources,bytes));
    a.mSelector=kAudioSelectorControlPropertyItemName;
    assert(HasProperty(NULL,control,0,&a));
    for(unsigned i=0;i<4;i++) {
        CFStringRef name=NULL;
        assert(!GetPropertyData(NULL,control,0,&a,4,&ids[i],sizeof name,&bytes,&name));
        assert(bytes==sizeof name && name && CFStringGetLength(name)>0);
        CFRelease(name);
    }
    a.mSelector=kAudioSelectorControlPropertyCurrentItem;
    assert(!IsPropertySettable(NULL,control,0,&a,&can)&&can);
    assert(!GetPropertyDataSize(NULL,control,0,&a,0,NULL,&bytes)&&bytes==16);
    assert(!SetPropertyData(NULL,control,0,&a,0,NULL,8,ids+1));
    assert(!SetPropertyData(NULL,control,0,&a,0,NULL,8,ids+1));
    assert(updates==1 && sourceUpdates==1);
    AudioObjectPropertyAddress device={'ssrc','inpt',0};
    assert(!GetPropertyData(NULL,kMicDevice,0,&device,0,NULL,sizeof ids,&bytes,ids));
    assert(bytes==8 && !memcmp(ids,kSources+1,8));
    assert(!SetPropertyData(NULL,kMicDevice,0,&device,0,NULL,sizeof kSources,kSources));
    assert(!GetPropertyData(NULL,control,0,&a,0,NULL,sizeof ids,&bytes,ids));
    assert(bytes==16 && !memcmp(ids,kSources,16) && updates==2 && sourceUpdates==2);
    sourceUpdates=updates=0;
    puts("PASS microphone selector discovery, item names, input scope and two-way selection");
}
#endif
static OSStatus notify(AudioServerPlugInHostRef h,AudioObjectID o,UInt32 n,const AudioObjectPropertyAddress *a){
#if TEST_MIC_CONTROL
    if (o==kMicSource) {
        assert(n==1 && a->mSelector==kAudioSelectorControlPropertyCurrentItem);
        assert(!pthread_mutex_trylock(&gSourceLock));
        pthread_mutex_unlock(&gSourceLock);
        ++sourceUpdates;return 0;
    }
#endif
    assert(o==kMicDevice && n==1 && a->mSelector=='ssrc');
    assert(!pthread_mutex_trylock(&gSourceLock));
    pthread_mutex_unlock(&gSourceLock);
    ++updates;return 0;
}
static unsigned char control[16384] __attribute__((aligned(16)));
static int16_t mic[SHENG_AUDIO_RING_FRAMES*2],speaker[SHENG_AUDIO_RING_FRAMES*2];
int main(void){
    AudioServerPlugInHostInterface fake={.PropertiesChanged=notify};
    gHost=&fake;
#if TEST_MIC_015
    checkMicActivationReads();
#endif
#if TEST_MIC_CONTROL
    checkMicDiscoveryAndFormats();
    checkSourceControl();
#endif
    AudioObjectPropertyAddress a={'ssrc','inpt',0};
    UInt32 size=0,value[4]={0};
    Boolean can=0;
    assert(HasProperty(NULL,kMicDevice,0,&a) && !HasProperty(NULL,kDevice,0,&a));
    assert(!IsPropertySettable(NULL,kMicDevice,0,&a,&can) && can);
    assert(!GetPropertyDataSize(NULL,kMicDevice,0,&a,0,NULL,&size) && size==16);
#if TEST_MIC_015
    assert(!GetPropertyData(NULL,kMicDevice,0,&a,0,NULL,12,&size,value));
    assert(size==12 && !memcmp(value,kSources,size) && !value[3]);
#else
    assert(GetPropertyData(NULL,kMicDevice,0,&a,0,NULL,12,&size,value));
#endif
    assert(!GetPropertyData(NULL,kMicDevice,0,&a,0,NULL,sizeof value,&size,value));
    assert(!memcmp(value,kSources,16));
    assert(setSources(value,0) && setSources(value,17) && setSources(NULL,4));
    UInt32 bad=0;
    assert(setSources(&bad,4) && !updates);
    for(UInt32 n=1;n<=4;n++){
        assert(!SetPropertyData(NULL,kMicDevice,0,&a,0,NULL,4*n,kSources));
        assert(!SetPropertyData(NULL,kMicDevice,0,&a,0,NULL,4*n,kSources) && updates==n);
        assert(!GetPropertyDataSize(NULL,kMicDevice,0,&a,0,NULL,&size) && size==4*n);
        assert(!GetPropertyData(NULL,kMicDevice,0,&a,0,NULL,size,&size,value));
        assert(!memcmp(value,kSources,4*n));
    }
    a=(AudioObjectPropertyAddress){'MCCs','glob',0};
    CFDictionaryRef dict=NULL;
    assert(!GetPropertyData(NULL,kMicDevice,0,&a,0,NULL,sizeof dict,&size,&dict));
    int count=0;
    assert(CFNumberGetValue(CFDictionaryGetValue(dict,CFSTR("MaxInputChannelCount")),kCFNumberIntType,&count));
    assert(count==4);CFRelease(dict);
    for(unsigned id=0;id<4;id++){
        unsigned ids[]={kOutStream,kInStream,kDpOutStream,kHphOutStream};
        unsigned widths[]={8,4,2,2};
        a=(AudioObjectPropertyAddress){kAudioStreamPropertyVirtualFormat,'glob',0};
        AudioStreamBasicDescription f;
        assert(!GetPropertyData(NULL,ids[id],0,&a,0,NULL,sizeof f,&size,&f));
        assert(f.mChannelsPerFrame==widths[id] && f.mBytesPerFrame==widths[id]*4);
    }
    assert(!gMicIoUsers && !gConnect && !gControl);
    puts("PASS HAL input data source query, readback, reentrant notify, widths and limits");
    gControl=(ShengAudioControl*)control;gIn=mic;gOut=speaker;
    gHostTicksPerFrame=500;gMicLocalAnchor=mach_absolute_time();
    AudioServerPlugInIOCycleInfo info={0};
    gControl->in_seq=8;gControl->state=ShengAudioInputRunning;
    const unsigned frames=SHENG_AUDIO_RING_FRAMES;
    gControl->in_written=frames+1;
    mic[2*frames-2]=8192;mic[2*frames-1]=-16384;
    mic[0]=4096;mic[1]=-4096;
    float dst[12]={0};
    info.mInputTime.mSampleTime=frames-1;
#define READ() assert(!DoIOOperation(NULL,kMicDevice,kInStream,0,kAudioServerPlugInIOOperationReadInput,3,&info,dst,NULL))
    READ();
    const float golden[]={.25,-.5,.25,-.5,.125,-.125,.125,-.125,0,0,0,0};
    assert(!memcmp(dst,golden,sizeof dst));
    assert(!setSources(kSources+1,4));
    READ();for(int i=0;i<4;i++)assert(dst[i]==-.5f);
    for(unsigned i=0;i<5;i++){
        gControl->in_seq=i<2 ? 9+i*2 : 12;
        if(i==2)info.mInputTime.mSampleTime=NAN;
        if(i==3)info.mInputTime.mSampleTime=0;
        if(i==4){info.mInputTime.mSampleTime=frames;gControl->state=0;}
        for(int j=0;j<12;j++)dst[j]=1;
        READ();
        for(int j=0;j<(i==3?4:12);j++) assert(dst[j]==0);
    }
    puts("PASS HAL four logical microphone channels over a two-channel simulated ring, wrap and generation checks");
    gControl->out_anchor_host=mach_absolute_time();
    gVolume=1;float data[16]={1,-1,1,-1,1,-1,1,-1,0,0,0,0,0,0,1,-1};
#define PLAY() assert(!DoIOOperation(NULL,kDevice,kOutStream,0,kAudioServerPlugInIOOperationWriteMix,2,&info,data,NULL))
    PLAY();assert(speaker[0]>=32766 && speaker[1]<=-32766 && speaker[2]>8189 && speaker[3]<-8189);
    gMuted=1;info.mOutputTime.mSampleTime=2;PLAY();
    for(int i=4;i<8;++i)assert(!speaker[i]);
    assert(!gMicIoUsers && !gConnect);
    puts("PASS HAL speaker fold-down, last channel pair, bounded gain and mute");
}
""")
    sp.run(['xcrun','--sdk','macosx','clang','-std=c11','-Wall','-Wextra','-Werror',
            '-Wno-unused-parameter','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-DTEST_MIC_CONTROL='+str(int(selector)),
            '-DTEST_MIC_015='+str(int(mic015)),
            '-I',device/'package',harness,'-framework','CoreFoundation','-framework','IOKit','-o',work/'test'],check=True)
    sp.run([work/'test'],check=True)

if out:
    from opd2404_product import walk
    adt=sp.check_output(['mtype','-i',out/'payload.img','::/EFI/UniXNU/Payloads/kernel.macho.adt'])
    nodes=dict(walk(adt))
    p=nodes['/product'][-1]
    assert int.from_bytes(p['builtin-mics'],'little')==4
    if '--j522-product-id' in sys.argv[2:]:
        from opd2404_product import J522_PRODUCT_ID
        assert p['product-id'] == J522_PRODUCT_ID
    elif '--opd-board-identity' in sys.argv[2:]:
        assert 'product-id' not in p
    else:
        assert len(p['product-id'])==20
    assert int.from_bytes(nodes['/product/audio'][-1]['acoustic-id'],'little')==2022
    assert int.from_bytes(p['medusa-overlay-app-capability'],'little')==1
    assert all(p[n]==b'' for n in ('ui-overlay-app','ui-pip','ui-pinned-app','ui-floating-live-app'))
    assert int.from_bytes(nodes['/chosen'][-1]['display-rotation'],'little')==270
    print('PASS packed J720 audio and multitasking flags, unchanged touch direction')

    probe=(out/'work/tree/build/native-legacy-display/iris33/PadIrisVideoProbe.cpp').read_text()
    assert 'progress(28)' in probe and 'cai-key-flow:' in (out/'work/tree/build/native-legacy-display/BoardServices.cpp').read_text()
    if '--rebuild-registration' in sys.argv:
        # Keep the unmodified LaunchServices path with no 009 cache-retention hook.
        if (out/'work/kern_exec.c').exists():
            assert 'opd_ls_complete(' not in (out/'work/kern_exec.c').read_text()
        assert not (out/'work/OpdLaunchServices.h').exists()
        obj = (out/'work/kern_exec.o').read_bytes()
        assert b'com.apple.LaunchServices-' in obj and b'cai-ls: clean 22G100 cache retained' not in obj
        assert b'cai-ls: clean 22G100 cache retained' not in (out/'kernel.macho').read_bytes()
        assert b'com.apple.LaunchServices-' in (out/'kernel.macho').read_bytes()
        print('PASS 012 original app registration path, no retained LaunchServices store hook')
    else:
        assert 'opd_ls_complete(path,' in (out/'work/kern_exec.c').read_text()
    with tempfile.TemporaryDirectory() as tmp:
        path=Path(tmp)
        source=path/'board.cpp'
        source.write_text(r"""
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <algorithm>
#include "OpdLaunchServices.h"
#include "OpdButtonSamples.h"
#include "OpdFrameState.h"
#include "OpdIrisStartup.h"
struct ArmSmmu4KTablePages {};
using IOOptionBits=unsigned;
using IOByteCount=size_t;
constexpr int kernel_task=0, kIOMemoryMapperNone=4, kIODirectionInOut=3,kIOReturnSuccess=0;
#define IONew(T,n) new T[n]
#define IODelete(p,T,n) delete[] p
static size_t cleanCount, made, completed, released, fail;
static void progress(unsigned) {}
void cleanToPoc(void* base,size_t n) {
    assert(n==16384 || n==4096);
    for(size_t i=0;i<n;++i) assert(!static_cast<uint8_t*>(base)[i]);
    ++cleanCount;
}
struct IOBufferMemoryDescriptor {
    alignas(16384) uint8_t bytes[16384];
    size_t length;
    uint64_t address;
    static IOBufferMemoryDescriptor *inTaskWithOptions(int,unsigned opts,size_t n,size_t align) {
        assert(align==16384 && opts==7);
        if(fail==1) return nullptr;
        auto *p=new IOBufferMemoryDescriptor;
        memset(p->bytes,0xab,sizeof p->bytes);
        p->length=n; p->address=0x40000+0x4000*made++;return p;
    }
    int prepare() {return fail==2;}
    void release() {++released; delete this;}
    void complete() {++completed;}
    uint64_t getPhysicalSegment(int offset,size_t *n,int map) {
        assert(!offset && map==kIOMemoryMapperNone);
        *n=length-(fail==3);
        return fail==4?address+4096:fail==5?(1ull<<36):address;
    }
    void *getBytesNoCopy() {return fail==6?nullptr:bytes;}
};
""" + probe[probe.index("struct TablePages {"):probe.index("int publishTable(")] + r"""
int main(){
  for(fail=1;fail<=6;fail++) {
    TablePages t{};t.limit=1ull<<36;
    uint64_t pa=0;volatile uint64_t *va=nullptr;
    assert(t.allocate(&t,&pa,&va) && !t.count && !pa && !va && !t.owner);
  }
  assert(made==released && completed+1==released && !cleanCount);
  fail=0;
  TablePages t{};t.limit=1ull<<36;
  uint64_t root=0,pa=0;volatile uint64_t *r=nullptr,*va=nullptr;
  auto alloc=[&](uint64_t *p, volatile uint64_t **v){return t.allocate(&t,p,v);};
  assert(!alloc(&root,&r) && t.boot.warm(alloc) && cleanCount==1 && made==released+1);
  assert(!alloc(&pa,&va) && pa==root+8192 && va==r+1024 && t.find(&t,pa)==va);
  va[0]=1;
  assert(!alloc(&pa,&va) && pa==root+4096 && va==r+512 && !va[0] && !r[0]);
  assert(alloc(&pa,&va) && t.count==3 && t.boot.count==0 && cleanCount==1);
  t.boot.restricted=false;
  assert(!alloc(&pa,&va) && t.count==4 && cleanCount==2);
  assert(t.find(&t,root)==r && t.overlaps(&t,root+8192,4096));
  t.pages[3].memory->release();t.owner->release();delete[] t.pages;
  assert(made==released);
  puts("PASS Iris native page spans, allocation failures, restricted table pool and growth");
  OpdButtonSamples b;
  b.sample(2,1);b.sample(0,2);b.sample(2,1);assert(!b.stable);
  b.sample(2,1);assert(b.stable==2);
  assert(b.deliver([](unsigned key){assert(key==2);return -1;}) && !b.sent);
  assert(!b.deliver([](unsigned key){assert(key==2);return 0;}) && b.sent==2);
  b.sample(10,2);b.sample(10,2);assert(b.stable==10);
  b.sample(8,1);b.sample(8,1);assert(b.stable==8);
  for(int i=0;i<16;i++) b.sample(0,0);
  assert(!b.stable);
  for(unsigned i=0;i<16;i+=2){
    b.sample(i,3);b.sample(i,3);assert(b.stable==i);
    assert(!b.deliver([&](unsigned k){assert(k==i);return 0;}));
  }
  puts("PASS key debounce, independent error recovery, HID retries and release");
  const uint8_t ids[]="com.apple.mobilesafari\0com.apple.mobileslideshow\0com.apple.Preferences";
  for(unsigned edge=0;edge<sizeof ids;++edge){
    unsigned initial=opd_ls_records(ids,edge,0),skip=edge>OpdLSTail?edge-OpdLSTail:0;
    assert(opd_ls_records(ids+skip,sizeof ids-skip,initial)==7);
  }
  assert(opd_ls_records(ids,sizeof ids-3,0)!=7);
  puts("PASS LaunchServices registration markers across read boundaries and missing entries");
  OpdRotationState cache{};
  auto a=cache.begin();assert(cache.canLoad(a,1) && !cache.canLoad(0,1));
  auto b2=cache.begin();assert(!cache.canLoad(a,1) && !cache.finish(a,1,1,true));
  assert(cache.finish(b2,1,1,true) && cache.canLoad(0,1) && !cache.canLoad(0,2));
  for(int i=0;i<256;++i)
    assert(opdPosterReject(i&1?2:0,i&2?4:1,i&4,i&8,i&16,!(i&32),!(i&64),!(i&128))==unsigned(i));
  assert(!opdPosterReject(1,1,0,0,0,1,1,1));
  puts("PASS stale texture rejection, same-batch reads and all 256 poster constraints");
}
""")
        sp.run(['xcrun','--sdk','macosx','clang++','-O1','-std=c++20',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-I',device/'package','-I',device/'drivers/QcomIris',
                '-I',root/'metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2',source,'-o',path/'board'],check=True)
        sp.run([path/'board'],check=True)
