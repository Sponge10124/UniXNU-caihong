#!/usr/bin/env python3
"""Replay the staged 22G100 tile wire, crop, bitstream and failure paths on the host."""
from pathlib import Path
import plistlib
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv) != 2:
    raise SystemExit("Run with assertions enabled and a staged build directory")
stage = Path(sys.argv[1]).resolve() / "work/tree/build/native-legacy-display/iris33"
kernel = stage / "kernel"
src = (kernel / "VtHost.cpp").read_text()
assert (kernel / "OpdTiles017.h").read_bytes() == (
    Path(__file__).resolve().parent.parent / "drivers/QcomIris/OpdTiles017.h").read_bytes()
obj = (stage / "VtHost.o").read_bytes()
assert b"vt-tiles017: ests" in obj and b"EncoderSupportsSourcePadding" in obj
for tag in ("ests", "epti", "etil", "ecti", "jcap", "esta", "efrm", "ecfr"):
    assert f'case cc("{tag}"):' in src
assert 's->tiles ? cc("TEcd") : cc("Efds")' in src
assert 's->tiles ? cc("TEem") : cc("Eemt")' in src
assert 's->encGopSize = 1;' in src and 's->encAllowBFrames = false;' in src
worker = src[src.index('void encoderWorkerMain('):]
assert worker.index('expireTiles(s);') < worker.index('s->eventHead != s->eventTail')
assert 'if (!requeueCapture(s, i) && tiles) return abortStart(-12912, 0, 0);' in src
assert 'closeDevice(s);\n    if (s->tiles) cancelTiles(s);' in src
assert '__atomic_store_n(&c->transportClosed, true, __ATOMIC_RELEASE)' in src

def part(a, b):
    i = src.index(a)
    return src[i:src.index(b, i)]

# Exercise the actual staged implementation. Mock only OS allocation,
# scheduling, transport, firmware and surface lookup.
program = r"""
#include "OpdTiles017.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace vtwire;
using Bytes = std::vector<uint8_t>;
using AbsoluteTime = uint64_t;
static constexpr bool VtEncoder = true;
static constexpr int THREAD_UNINT=0, THREAD_TIMED_OUT=1, kMillisecondScale=1;
static constexpr int MediaEvtError=0, MediaEvtDqbuf=1, TypeCaptureMplane=9, BufFlagError=0x40, BufFlagLast=0x100000;
struct V4l2Buffer { unsigned index, type; };
static int vt_host_frames_out=0, vt_host_frames_in=0, vt_host_replies=0;
static uint64_t ticks=0;
static int lastFail=0;
static void failed(int stage, int) { lastFail=stage; }
#define IOLog(...) do { if(false) std::printf(__VA_ARGS__); } while(false)
static void *IOMalloc(size_t n) { return malloc(n); }
static void *IOMallocZero(size_t n) { return calloc(1,n); }
static void IOFree(void *p, size_t) { free(p); }
static void IOLockLock(int) {}
static void IOLockUnlock(int) {}
static void IOLockWakeup(int,void*,bool) {}
static int IOLockSleepDeadline(int,void*,uint64_t,int) { return THREAD_TIMED_OUT; }
static uint64_t mach_absolute_time() { return ticks; }
static void clock_interval_to_deadline(int ms,int,uint64_t *t) { *t=ticks+ms; }
""" + part("struct SurfaceView {", "constexpr uint32_t LockResultBytes") + \
    part("struct Event {", "struct Session {") + r"""
static SurfaceView input;
static int openSurfaceClient(int) { return 1; }
static int processSurfaceClient(int) { return 1; }
template<class T> static bool lookupSurface(int,unsigned,SurfaceView &v,T) { v=input; return true; }
struct Client {
    bool transportClosed=false;
    int transport=0, pid=0, task=0;
    bool (*send)(int,const uint8_t*,uint32_t);
};
struct Session {
    Client *client=nullptr;
    int lock=0,surfaceLock=0,surfaces=0,holder=0;
    struct { uint32_t id; SurfaceView view; } known[64];
    unsigned knownCount=0, knownNext=0;
    struct { uint8_t *bytes; bool queued; } capture[1];
    uint8_t uuid[16]={1};
    uint32_t width=0,height=0,codec=cc("hvc1");
    bool encoder=true, workerRunning=false, stopping=false, outputStreaming=false;
    uint64_t lastInputAt=0,finishRequest=0,finishDeadline=0;
    bool finishWanted=false,draining=false;
    Event events[64];
    unsigned eventHead=0, eventTail=0;
""" + part("    bool tiles = false;", "    uint8_t replyUuid") + r"""
};
static std::vector<Bytes> packets;
static bool guestReject=false;
static int descriptorAction=0;
static int queueResult=0;
static Session *live;
template<class T> static int queueBuffer(Session*, const V4l2Buffer &b, T&) {
    assert(b.index==0 && b.type==TypeCaptureMplane);
    return queueResult;
}
static void endEncodeDrain(Session*) {}
static bool sendMock(int,const uint8_t *m,uint32_t n) {
    assert(!live->client->transportClosed);
    packets.emplace_back(m,m+n);
    Header h;
    assert(header(m,n,h));
    if (h.type==cc("TEem") && h.flags==FlagHostRequest) {
        assert(live->awaitedRequest==h.request);
        live->replied=true;
        live->replyError=guestReject?-12912:0;
    }
    return true;
}
static uint32_t encoderDevice() { return 1; }
static int encoderCommand(Session*,uint32_t) { return 0; }
""" + part("bool requeueCapture(Session *", "// Select temporal layers") + \
    part("void enqueueMediaEvent(", "// The device's events") + r"""
static int startEncoder(Session *s,const uint8_t*,uint32_t,bool tile) {
    assert(tile);
    if (!requeueCapture(s,0)) return -12912;
    s->workerRunning=s->outputStreaming=true;
    return 0;
}
""" + part("bool sendToGuest(Client *", "// A request of the host's") + r"""
static bool hostRequest(Session *s, Writer &w, const uint8_t *bytes, uint64_t) {
    if (descriptorAction==1) ticks+=2000;
    if (descriptorAction==2) enqueueMediaEvent(s,Event{});
    if (descriptorAction==3) s->stopping=true;
    return sendToGuest(s->client,w,bytes);
}
""" + part("enum : uint32_t { IocEncoderCmd", "bool feedFrame(Session *") + \
    part("Session::Frame *findFrame", "int encoderCommand(Session *") + \
    part("void expireTiles(Session *", "void endEncodeDrain(Session *") + \
    part("void cancelTiles(Session *", "void teardown(Session *") + \
    part("int startTiles(Session *", "Session *findSession(Client *") + r"""
static uint32_t tag(const Bytes &p) { return be32(p.data()+8); }
static int status(const Bytes &p) {
    int32_t err=1;
    assert(paramS32(p.data(),p.size(),cc(",err"),err));
    return err;
}
static void savePlist(const Bytes &p,uint32_t key,const char *name) {
    Param dict;
    assert(param(p.data(),p.size(),key,dict) && dict.type==cc("=pls"));
    FILE *stream=fopen(name,"wb");
    assert(stream && fwrite(dict.value,1,dict.size,stream)==dict.size);
    fclose(stream);
}
int main() {
    uint8_t m[512]={}, uuid[16]={0xaa,0xbb};
    Client client{};
    client.send=sendMock;
    Session session{};
    Session *s=live=&session;
    s->client=&client;
    Writer a(m,sizeof m);
    a.header(cc("ests"),FlagRequest,s->uuid,1);
    a.tileSize(cc(",twh"),512,256);
    assert(!memcmp(m+60,"=32s",4));
    assert(startTiles(s,m,a.size()-1)==-12902);
    put32(m+64,4097);
    assert(startTiles(s,m,a.size())==-12902);
    put32(m+64,512);
    s->codec=cc("avc1");
    assert(startTiles(s,m,a.size())==-12908);
    s->codec=cc("hvc1");
    assert(startTiles(s,m,a.size())==0 && packets.size()==2);
    assert(tag(packets[0])==cc("TEsa") && tag(packets[1])==cc("TEsr"));
    uint32_t w=0,h=0;
    assert(opdtiles::dimensions(packets[0].data(),packets[0].size(),w,h) && w==512 && h==256);
    savePlist(packets[0],cc(",pba"),"tile.plist");
    savePlist(packets[1],cc(",cba"),"canvas.plist");
    savePlist(packets[1],cc(",ter"),"req.plist");
    s->encProfile=2;
    assert(prepareTiles(s)==-12905);
    s->encProfile=0;
    queueResult=1;
    assert(prepareTiles(s)==-12912 && s->tileError==-12912 && lastFail==54);
    queueResult=lastFail=s->tileError=0;
    assert(!prepareTiles(s));
    // An edge tile on a padded canvas. Supply an opaque token distinct
    // from the hardware ordinal and from VT's message request number.
    Header t;
    t.type=cc("etil"); t.request=5;
    const int64_t opaque=INT64_MIN;
    Writer q(m,sizeof m);
    q.header(t.type,FlagRequest,s->uuid,t.request);
    q.s64(cc(",til"),opaque);
    q.uuid(cc(",uui"),uuid);
    const unsigned at=q.size();
    q.tileSize(cc(",tio"),2,2);
    put32(m+at+12,cc("=32p"));
    q.tileSize(cc(",tia"),3,3);
    input.base=1; input.size=72; input.format=cc("420v"); input.planes=2;
    input.plane[0]={6,6,0,8};
    input.plane[1]={3,3,48,8};
    uint32_t id=7;
    assert(queueEncodeFrame(s,m,q.size(),&id,0,&t)==-12902);
    put32(m+at+16,1);
    assert(queueEncodeFrame(s,m,q.size(),&id,1,&t)==-12902);
    put32(m+at+16,2);
    assert(queueEncodeFrame(s,m,q.size(),&id,1,&t)==0);
    auto &f=s->frames[0];
    assert(f.forceKey && f.frame==1 && f.tileToken==opaque && f.tileRequest==5);
    assert(f.view.plane[0].offset==18 && f.view.plane[1].offset==58);
    auto bad=input;
    bad.size=69;
    assert(!opdtiles::crop(bad,{2,2,3,3}));
    bad=input; bad.plane[0].bytesPerRow=UINT64_MAX;
    assert(!opdtiles::crop(bad,{0,0,2,2}));
    bad=input; bad.format=cc("BGRA");
    assert(!opdtiles::crop(bad,{0,0,2,2}));
    uint8_t raw[72],dst[36]={};
    for (unsigned i=0;i<sizeof raw;++i) raw[i]=uint8_t(i);
    assert(!opdtiles::copy(f.view,raw,dst,35,6,4));
    assert(opdtiles::copy(f.view,raw,dst,sizeof dst,6,4));
    assert(dst[0]==18 && dst[5]==20 && dst[23]==36);
    assert(dst[24]==58 && dst[28]==60 && dst[35]==69);
    auto full=f.view;
    full.format=cc("420f"); raw[18]=0; raw[19]=255; raw[58]=128;
    assert(opdtiles::copy(full,raw,dst,sizeof dst,6,4));
    assert(dst[0]==16 && dst[1]==235 && dst[24]==128);
    packets.clear();
    // Synthetic Annex B bytes test packaging, not image decodability.
    Bytes stream;
    auto nal=[&](int type,int len) {
        stream.insert(stream.end(),{0,0,0,1,uint8_t(type*2),1});
        stream.insert(stream.end(),len,0x41);
    };
    nal(32,20); nal(33,30); nal(34,6); nal(19,36000);
    s->capture[0].bytes=stream.data();
    handleCoded(s,0,stream.size(),0,f.frame);
    assert(s->frameHead==s->frameTail && vt_host_frames_out==1 && !lastFail);
    assert(packets.size()==5 && tag(packets[0])==cc("TEcd"));
    savePlist(packets[0],cc(",ext"),"format.plist");
    assert(tag(packets[1])==cc("etil") && status(packets[1])==0 && be64(packets[1].data()+32)==5);
    int32_t flags=0;
    assert(paramS32(packets[1].data(),packets[1].size(),cc(",efl"),flags) && flags==1);
    Bytes sample;
    for (size_t i=2;i<packets.size();++i) {
        const auto &msg=packets[i];
        assert(tag(msg)==cc("TEem") && msg.size()<=16384);
        assert(be32(msg.data()+12)==(i==4?2:16));
        Param p;
        if (i==2) {
            int64_t token=0;
            assert(paramS64(msg.data(),msg.size(),cc(",til"),token) && token==opaque);
            assert(param(msg.data(),msg.size(),cc(",uui"),p) && p.size==16 && !memcmp(p.value,uuid,16));
        }
        assert(param(msg.data(),msg.size(),cc(",sbf"),p) && p.type==cc("=sbf"));
        sample.insert(sample.end(),p.value,p.value+p.size);
    }
    Atom data;
    assert(be32(sample.data())==sample.size() && be32(sample.data()+4)==cc("sbuf"));
    assert(find(sample.data()+8,sample.size()-8,cc("sdat"),data));
    assert(data.size==36006 && be32(data.body)==36002 && data.body[4]==38);
    s->finishWanted=true; s->finishRequest=9;
    answerEncodeFinish(s);
    assert(tag(packets.back())==cc("ecti") && !status(packets.back()));
    // A non-independent slice must fail despite a firmware keyframe flag.
    packets.clear();
    assert(!queueEncodeFrame(s,m,q.size(),&id,1,&t));
    stream.clear(); nal(1,40);
    s->capture[0].bytes=stream.data();
    handleCoded(s,0,stream.size(),BufFlagKeyframe,2);
    assert(packets.size()==1 && tag(packets[0])==cc("etil") && status(packets[0])==-12912);
    s->finishWanted=true;
    answerEncodeFinish(s);
    assert(tag(packets.back())==cc("ecti") && status(packets.back())==-12912);
    packets.clear(); s->tileError=0;
    assert(!queueEncodeFrame(s,m,q.size(),&id,1,&t));
    ticks=2500;
    expireTiles(s);
    assert(s->frameTail==s->frameHead && status(packets.back())==-12912);
    packets.clear(); s->tileError=0;
    assert(!queueEncodeFrame(s,m,q.size(),&id,1,&t));
    stream.clear(); nal(20,40);
    s->capture[0].bytes=stream.data(); guestReject=true;
    handleCoded(s,0,stream.size(),0,4);
    assert(packets.size()==2 && lastFail==105 && vt_host_frames_out==1 && s->tileError==-12912);
    puts("PASS 017 HEVC tile geometry, canvas bounds, edge replication, fragmented samples, failure and timeout");
    guestReject=false;
    auto queue=[&](uint64_t request) {
        t.request=request;
        assert(queueEncodeFrame(s,m,q.size(),&id,1,&t)==0);
    };
    for (int action : {1,2,3}) {
        // Delay, device error and shutdown while the guest is answering TEcd.
        packets.clear(); s->tileError=0; s->replyError=0;
        s->describedToGuest=false; descriptorAction=action;
        queue(10+action);
        handleCoded(s,0,stream.size(),0,s->frameHead);
        assert(packets.size()==2 && tag(packets[0])==cc("TEcd") && tag(packets[1])==cc("etil"));
        assert(status(packets[1])==(action==3?-12903:-12912) && s->frameTail==s->frameHead);
        s->stopping=false;
    }
    descriptorAction=0;
    packets.clear(); s->tileError=0; queue(15);
    queueResult=1;
    handleCoded(s,0,stream.size(),0,s->frameHead);
    assert(packets.size()==1 && tag(packets[0])==cc("etil") && status(packets[0])==-12912);
    queueResult=0;
    packets.clear(); s->tileError=0; queue(16);
    enqueueMediaEvent(s,Event{});
    enqueueMediaEvent(s,Event{MediaEvtDqbuf,TypeCaptureMplane,0,8,0,s->frameHead});
    assert(s->tileError==-12912);
    expireTiles(s);
    handleCoded(s,0,stream.size(),0,s->frameHead);
    assert(packets.size()==1 && status(packets[0])==-12912);
    packets.clear(); s->tileError=0; queue(17); queue(18); queue(19);
    s->frames[(s->frameTail+1)%64].frame=INT64_MIN;
    s->finishWanted=true; s->finishRequest=20;
    cancelTiles(s); cancelTiles(s);
    assert(packets.size()==3 && be64(packets[0].data()+32)==17 && be64(packets[1].data()+32)==19);
    assert(tag(packets[2])==cc("ecti") && be64(packets[2].data()+32)==20);
    for (auto &msg: packets) assert(status(msg)==-12903);
    assert(!s->eventHead && !s->eventTail && !s->finishWanted && s->frameHead==s->frameTail);
    packets.clear(); queue(21); s->finishWanted=true;
    client.transportClosed=true;
    cancelTiles(s);
    assert(packets.empty() && !s->finishWanted && s->frameHead==s->frameTail);
    puts("PASS 017 late TEcd, media event backlog, failed CAPTURE requeue, cancellation and closed transport");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    (d / "tiles.cpp").write_text(program)
    sp.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++17", "-O1",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            "-Wall", "-Wextra", "-Werror", "-I", kernel, "tiles.cpp", "-o", "tiles"],
           cwd=d, check=True)
    sp.run([d / "tiles"], cwd=d, check=True)
    def props(name):
        return plistlib.loads((d / f"{name}.plist").read_bytes())
    tile, canvas, req = props("tile"), props("canvas"), props("req")
    assert tile["Width"] == 512 and tile["Height"] == 256
    assert canvas["PixelFormatType"] == [int.from_bytes(b"420v", "big")]
    assert "Width" not in canvas and "Height" not in canvas
    assert req["HorizontalOffsetAlignment"] == req["VerticalOffsetAlignment"] == 2
    hvcc = props("format")["SampleDescriptionExtensionAtoms"]["hvcC"]
    assert hvcc[0] == 1 and hvcc[22] == 3
    print("PASS 017 staged VtHost object, TEsa, TEsr and TEcd dictionaries")
