#!/usr/bin/env python3
"""Run the 22G100 dispatch/observation code against a simulated IORegistry and ring."""
import os
from pathlib import Path
import subprocess
import tempfile

here = Path(__file__).resolve().parent
root = here.parents[2]
package = here.parent / "package"
tree = Path(os.environ.get("UNIXNU_TREE", root / "build/unixnu-out/caihong/ipados-18.6.2-22G100/opd2404_ipados18/tree"))
source = here / "opd2404-check-gestures.py"
# Reuse the report objects, including asserts on all event fields. Supply just
# the IORegistry and time/serialization interfaces absent on the host.
env = {"__file__": str(source)}
exec(source.read_text().split("with tempfile.TemporaryDirectory(")[0], env)
cpp = env["cpp"].split("static unsigned gestures = ")[0]
cpp = cpp.replace("unsigned getType() const", """uint64_t getTimeStamp() const { return now; }
    uint64_t getTimeStampOfType(IOHIDEventTimestampType t) const {
        assert(t==kIOHIDEventTimestampTypeDefault); return now;
    }
    unsigned getType() const""").replace("case 0xb0019:", "case 0xb001d: return 0; case 0xb0019:")
cpp = cpp.replace("struct IOHIDEvent : OSObject {", "extern uint64_t now; struct IOHIDEvent : OSObject {")
monitor = (package / "OPDTouchRouteMonitor.h").read_text().split('#include "OPDTouchRoute.h"')[1]
cpp = cpp.replace("struct OSObject {", """struct OSSerialize;
struct OSObject {
    unsigned references = 1;
    virtual bool serialize(OSSerialize *) { return false; }
    virtual void retain() { ++references; }
    virtual void release() { assert(references); if (!--references) delete this; }
""")
cpp = cpp.replace("struct IOHIDEventDriver {", r'''
#include <string>
#include "OPDTouchRoute.h"
#include "OPDTouchRouteDisplay.h"
#define CAIHONG_HID_22G100 1
#define OSDynamicCast(type, obj) dynamic_cast<type *>(obj)
#define OSSafeReleaseNULL(p) do { if(p) (p)->release(); (p) = nullptr; } while (0)
using std::string;
void *IOMallocZero(size_t bytes) { return calloc(1,bytes); }
void IOFree(void *p,size_t) { free(p); }
uint64_t now = 1;
bool enabled = false;
uint64_t mach_absolute_time() { return now; }
void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *dst) { *dst = ns; }
bool PE_parse_boot_argn(const char *arg, unsigned *v, size_t size) {
    assert(!strcmp(arg,"hid-route") && size == sizeof(*v));
    *v = enabled; return enabled;
}
struct OSSerialize : OSObject {
    string value;
    static OSSerialize *withCapacity(unsigned n) { assert(n == 4096); return new OSSerialize; }
    void clearText() { value.clear(); }
    unsigned getLength() { return value.size()+1; }
    const char *text() { return value.c_str(); }
};
struct OSString : OSObject {
    string value;
    const char *getCStringNoCopy() { return value.c_str(); }
};
struct OSIterator : OSObject {
    std::vector<OSObject *> data;
    size_t i = 0;
    OSObject *getNextObject() { return i < data.size() ? data[i++] : nullptr; }
};
constexpr int gIOServicePlane = 17;
struct IORegistryEntry : OSObject {
    unsigned serial = 0, calls = 0;
    std::vector<OSObject *> clients;
    bool noDebug = false;
    OSString name;
    string xml;
    bool metaCast(const char *s) const override { return !strcmp(s,"IOHIDEventServiceUserClient"); }
    OSObject *copyProperty(const char *key) {
        OSObject *p = this;
        if (!strcmp(key, "IOUserClientCreator")) p = &name;
        else { assert(!strcmp(key, "DebugState")); if (noDebug) return nullptr; }
        p->retain(); return p;
    }
    OSIterator *getChildIterator(int plane) {
        assert(plane == gIOServicePlane);
        ++calls;
        auto it = new OSIterator;
        it->data = clients; return it;
    }
    bool serialize(OSSerialize *out) override { out->value = xml; return true; }
    uint64_t getRegistryEntryID() { return serial; }
};
''' + monitor + r'''
static IORegistryEntry bb, hid;
volatile uint32_t opd_touch_raw_stats[8], opd_touch_draw_stats[8], opd_touch_selection_stats[8];
unsigned int kdebug_enable = 1;
static string nextState;
struct IOHIDEventDriver : IORegistryEntry {''').replace('++dispatches;', '++dispatches; bb.xml = nextState;')
cpp += r'''
string numberTag(const char *label, uint64_t n) {
    char t[200];
    snprintf(t, sizeof t, "<key>%s</key><integer size=\"64\" ID=\"7\">0x%llx</integer>", label, (unsigned long long)n);
    return t;
}
string queue(uint64_t head, uint64_t tail, uint64_t count, unsigned dropped=0, unsigned kind=11) {
    return "<dict ID=\"0\"><key>EventQueue</key><dict ID=\"2\">"+numberTag("head",head)+
        numberTag("tail",tail)+numberTag("NotificationCount",count)+"</dict>"+
        (count ? numberTag("EnqueueEventCount",count)+numberTag("LastEventType",kind) : "")+
        (dropped ? numberTag("DroppedEventCount",dropped) : "")+"</dict>";
}
int main(int argc, char **) {
    using namespace opdroute;
    static_assert(cancelBit == kIOHIDDigitizerEventCancel && edgeBit == kIOHIDDigitizerEventFromEdgeTip);
    assert(creator("pid 74, backboardd") == BB && creator("pid 8, hidd") == HID);
    assert(creator(nullptr) == Unknown && creator("pid ?, backboardd") == Unknown);
    assert(creator("backboardd_helper") == Other && creator("pid 77, xbackboardd") == Other);
    Queue q;
    assert(!q.parse(nullptr) && !q.parse("<dict></dict>"));
    assert(!q.parse(("<dict><key>EventQueue</key><dict></dict>"+numberTag("head",4)+numberTag("tail",4)+"</dict>").c_str()));
    string bad = queue(0,4,2);
    bad.replace(bad.find("0x4"),3,"0xzz");
    assert(!q.parse(bad.c_str()));
    assert(!q.parse(queue(0x100000000ull,0,1).c_str()));
    assert(q.parse(queue(4,4,0x100000001ull).c_str()) && q.attempts == 0x100000001ull);
    assert(q.parse(queue(0,0,0).c_str()) && !q.attempts && !q.drops);
    Track track;
    Queue a{128,65532,12,1,11,9}, b{512,240,13,1,11,9};
    track.observe(8,BB,a);
    track.pair(a,b);
    assert(track.sampled==1 && track.enqueued==1 && !track.read);
    b.head=1024;
    track.observe(8,BB,b);
    assert(!track.read);
    b.head=b.tail;
    track.observe(8,BB,b);
    assert(track.read==1);
    track.observe(18,BB,b);
    assert(!track.read && !track.sampled);
    track.pair(b,Queue{240,480,14,1,11,10});
    track.observe(18,BB,q);
    assert(!track.read && !track.enqueued && !track.sampled);
    IOService provider;
    enabled = argc == 1;
    OPDTouchDriver driver;
    IOHIDEventDriver *current = &driver;
    assert(current->handleStart(&provider));
    auto send = [&](unsigned mask, bool touch, int x, string state) {
        IOHIDEvent f(1,mask,touch,x,mid);
        Group g(mask | 0x40, {&f});
        nextState = state;
        g.touch=touch;
        current->send(&g,mask|0x40,{mask});
        assert(f.x==x && f.y==mid && g.x==mid && g.y==mid);
        assert(!f.writes && !g.writes);
        assert(hid.references==1 && bb.references==1 && bb.name.references==1 && hid.name.references==1);
        now+=110000000;
    };
    char line[160] = {};
    auto report = [&](const char *want) {
        assert(opd_route_line(line, sizeof line, 1)>0);
        if (!strstr(line,want)) { fprintf(stderr,"%s does not contain %s\n",line,want); abort(); }
    };
    assert(!opd_route_line(line,sizeof line,1));
    opd_touch_raw_stats[0]=1;
    opd_touch_raw_stats[1]=24;
    opd_touch_draw_stats[1]=1743;
    opd_touch_draw_stats[4]=32;
    if (!enabled) {
        send(downMask,true,mid,queue(0,0,0));
        assert(!driver.calls && !opd_route_line(line,sizeof line,1) && !opd_route_line(line,sizeof line,0));
        puts("PASS disabled: no sampling, no display or log output");
        return 0;
    }
    report("Q0 RAW1/24/0 MS1743 F32");
    send(downMask,true,mid,queue(0,0,0));
    report("NONE P0 MOVE0 S0");
    bb.serial = 9; hid.serial = 77;
    driver.clients={&hid,&bb};
    bb.name.value="pid 52, backboardd"; hid.name.value="pid 34, hidd";
    hid.xml=queue(256,256,60);
    send(positionBit,true,mid,queue(0,0,0)); // Position bit without displacement
    send(positionBit,true,mid+100,queue(0,240,1));
    report("BB P2 MOVE1 S1 IN1 READ0 DROP0 MISS0 X0");
    bb.xml=queue(240,240,1);
    send(positionBit,true,mid+150,queue(480,480,2));
    report("BB P3 MOVE2 S2 IN2 READ2 DROP0 MISS0 X0");
    send(positionBit,true,mid+200,queue(480,480,3,1));
    send(positionBit,true,mid+250,queue(480,480,3,1));
    send(positionBit,true,mid+300,queue(720,720,4,1,3));
    send(positionBit,true,mid+350,queue(1200,1200,6,1));
    report("S6 IN2 READ2 DROP1 MISS1 X2 T1");
    send(positionBit,true,mid+400,queue(1200,1440,7,1));
    report("S7 IN3 READ2");
    bb.xml=queue(1440,1440,7,1);
    send(upMask,false,mid+400,queue(1680,1680,8,1));
    report("S7 IN3 READ3 DROP1 MISS1 X2");
    printf("PASS observed simulated client: %s\n",line);
    std::vector<uint32_t> frame(3000*2120+2,0x456789ab);
    uintptr_t addr = reinterpret_cast<uintptr_t>(&frame[1]);
    size_t bytes=3000*2120*4;
    assert(!opdRouteDisplay(addr,bytes-1,3000,2120,line,strlen(line)));
    assert(!opdRouteDisplay(addr,bytes,2120,3000,line,strlen(line)));
    assert(!opdRouteDisplay(addr,bytes,3000,2120,line,151));
    for (unsigned n : {1u,76u,77u,92u,93u,116u,117u,150u}) {
        string text(n,'M');
        assert(opdRouteDisplay(addr,bytes,3000,2120,text.c_str(),n));
    }
    unsigned colored=0;
    for (size_t i=0;i<frame.size();++i) if(frame[i]!=0x456789ab) {
        assert(i>=128*3000+1 && i<212*3000+1);
        colored+=frame[i]==0xffa7ffcf;
    }
    assert(colored>300);
    bb.noDebug=true;
    send(downMask,true,mid,queue(0,0,0));
    report("HID P8 MOVE7 S0 IN0 READ0");
    driver.clients={&bb};
    send(upMask,false,mid,queue(0,0,0));
    report("Q2");
    bb.noDebug=false; bb.xml="bad";
    send(downMask,true,mid,queue(0,0,0));
    report("Q3");
    now+=26000000000ull;
    assert(!opd_route_line(line,sizeof line,1) && opd_route_line(line,sizeof line,0)>0);
    // Exercise the real driver, including native tagging and actual sampling.
    bb.xml=queue(0,0,0);
    auto edgeFrame=[&](unsigned mask, bool touch, int y, string state) {
        IOHIDEvent f(5,mask,touch,mid,y);
        f.range=touch;
        Group g(mask,{&f});
        g.touch=touch;
        nextState=state;
        current->send(&g,mask|edgeBit,{mask|edgeBit});
        assert(g.writes==1 && f.writes==1 && g.y==mid && f.y==y);
        // Mirror the scalar arguments of the 22G100 HID and UIKit signposts.
        uint64_t stamp=now;
        opd_touch_signpost(0,0x05238100,stamp,22,11,0);
        opd_touch_signpost(0,0x05238144,stamp,0,0,0);
        opd_touch_signpost(0,0x0523814a,stamp,0,0,0);
        opd_touch_signpost(0,0x05238044,stamp,0,0,0);
        opd_touch_signpost(0,0x052380c0,stamp,0,0,0);
        opd_touch_signpost(1,0x05238080,stamp,11,0,0);
        opd_touch_signpost(1,0x2b870104,22,11,0,stamp);
        opd_touch_signpost(1,0x2b8700f4,11,stamp,0,0);
        opd_touch_signpost(1,0x2b8701ac,1<<16,stamp,0,0);
        opd_touch_signpost(1,0x2b8700f8,11,stamp,1,0);
        if (mask==positionBit) {
            opd_touch_signpost(1,0x2b8701a8,0,1,0,0);
            opd_touch_signpost(1,0x2b870180,0,0,0,0);
            opd_touch_signpost(1,0x2b87010c,0,0,0,0);
            opd_touch_signpost(1,0x2b8701e0,0,0,0,0);
            opd_touch_signpost(1,0x2b840344,0,0,0,0);
            for (unsigned v: {2u, 2u, 5u}) {
                opd_touch_signpost(1,0x2b840340,0,0,0,0);
                opd_touch_signpost(1,0x2b840350,v,0,0,0);
            }
        }
        now+=110000000;
    };
    edgeFrame(downMask,true,full-3,queue(240,240,1));
    edgeFrame(positionBit,true,mid,queue(240,480,2));
    report("BB P9 MOVE8 S1 IN1 READ0");
    report("H804/804");
    bb.xml=queue(480,480,2);
    edgeFrame(upMask,false,mid,queue(720,720,3));
    report("S1 IN1 READ1 DROP0 MISS0");
    report("H804/804");
    puts("PASS native driver edge move H804/804 reaches simulated BB queue and drains");
    // Reuse the same index for a gesture that begins in the middle. The
    // overlay retains the last sampled move, but the counters span gestures.
    auto middleFrame=[&](unsigned mask, bool touch, int y, unsigned n) {
        IOHIDEvent f(5,mask,touch,mid,y);
        Group g(mask,{&f});
        g.touch=touch;
        nextState=queue(n*240,n*240,n);
        current->send(&g,mask,{mask});
        assert(!g.writes && !f.writes && f.y==y);
        now+=110000000;
    };
    middleFrame(downMask,true,mid,4);
    report("H804/804");
    middleFrame(positionBit,true,mid-1200,5);
    middleFrame(upMask,false,mid-1200,6);
    report("BB P10 MOVE9 S2 IN2 READ2 DROP0 MISS0");
    report("H4/4");
    puts("PASS edge then middle on the same index: H804/804 becomes H4/4, both samples counted and drained");
    char path[160], flow[160], dispatch[160];
    assert(!opd_touch_dispatch_summary(path,flow,dispatch,16));
    assert(opd_touch_dispatch_summary(path,flow,dispatch,sizeof(path)));
    assert(strstr(path," E1 M1 U1 TAG1 PX1500 MS220 GAP110 ERR0/0/0/0"));
    assert(strstr(path," H807/804"));
    assert(strstr(flow,"FLOW K1 S1 V1 F1 SYS1 B0 Q1 SB1 UI1 DU5/5/5 LAG0 G1/0/0/1 DL1"));
    assert(strstr(dispatch,"DISP IN1 OUT1 RDY1 FL0 APP1 WIN1 R0 DU5/5/5 MS0 ALL3/3 CLK1 CS1/3/3/1"));
    assert(!opdRouteDisplay(addr,bytes,3000,2120,path,strlen(path),4));
    assert(opdRouteDisplay(addr,bytes,3000,2120,path,strlen(path),1));
    assert(opdRouteDisplay(addr,bytes,3000,2120,flow,strlen(flow),2));
    assert(opdRouteDisplay(addr,bytes,3000,2120,dispatch,strlen(dispatch),3));
    assert(frame.front()==0x456789ab && frame.back()==0x456789ab);
    printf("PASS simulated sequence retained after second gesture\n%s\n%s\n%s\n",path,flow,dispatch);
    // The 24A446 reference keeps the original mask and ORs 0x800 into the
    // collection. Previously tagged frames must pass unchanged.
    Monitor native;
    native.start();
    bb.xml=queue(0,0,0);
    IOHIDEvent finger27(5,0x807,true,mid,full-4);
    Group hand27(0x807,{&finger27});
    assert(!native.begin(&driver,&hand27,&finger27,false));
    now+=110000000;
    hand27.mask=finger27.mask=0x804;
    finger27.y-=500;
    assert(native.begin(&driver,&hand27,&finger27,false));
    bb.xml=queue(0,240,1);
    native.finish(true);
    report("BB P1 MOVE1 S1 IN1 READ0 DROP0 MISS0");
    now+=110000000;
    bb.xml=queue(240,240,1);
    hand27.touch=finger27.touch=false;
    hand27.mask=finger27.mask=0x803;
    assert(!native.begin(&driver,&hand27,&finger27,false));
    report("BB P1 MOVE1 S1 IN1 READ1 DROP0 MISS0");
    assert(!hand27.writes && !finger27.writes);
    puts("PASS 27-shaped 0807/0804/0803: one movement, one enqueue, one drain, zero rewrites");
    puts("PASS disabled, owner, malformed XML, stationary, queue wrap, backlog, drop, missed, overlap, drain, new client, reset, overlay bounds and timeout");
}
'''
with tempfile.TemporaryDirectory(prefix="opd-route-") as work:
    out=Path(work)/"check"
    subprocess.run(["xcrun", "clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    "-I",package,"-I",tree/"scripts/fbconsole","-I",root/"drivers/opd2404-src",
                    "-x","c++","-","-o",out],input=cpp,text=True,check=True)
    subprocess.run([out,"off"],check=True)
    subprocess.run([out],check=True)
