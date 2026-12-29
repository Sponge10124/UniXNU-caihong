"""Host test of the real OPD2404 point-coordinate, publish and report 3 code, with an in-memory HID receiver."""
from pathlib import Path
import subprocess as sp
import tempfile

here = Path(__file__).resolve().parent
root = here.parents[2]
source = root / 'drivers/opd2404-src'
touch = (source/'TouchProbe.cpp').read_text()
hid = (source/'NativeHidInput.cpp').read_text()

def extract(text, start, stop):
    a = text.index(start)
    return text[a:text.index(stop, a)]

cpp = r"""
#include "NvtTouchCore.h"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#define TOUCH_FINGERS 10
#define OSSafeReleaseNULL(x) delete x
namespace edge { unsigned native_touch_hid_multi[3]; }
using IOReturn = int;
enum { kIOReturnNoMemory=-1, kIODirectionNone, kMillisecondScale };
struct IOBufferMemoryDescriptor {
    unsigned char data[62];
    static IOBufferMemoryDescriptor *withBytes(const void *bytes,size_t n,int) {
        auto *buf = new IOBufferMemoryDescriptor;
        assert(n==sizeof(buf->data));
        memcpy(buf->data,bytes,n);
        return buf;
    }
};
uint32_t native_touch_seq, native_touch_count, native_touch_hid_reports, cai_panel_turn, cai_touch_metrics[14];
int native_touch_ids[NVT_SLOTS], native_touch_xs[NVT_SLOTS], native_touch_ys[NVT_SLOTS];
void *gTouchSinkContext;
void (*gTouchSink)(void*);
int status, last;
unsigned char packet[62], prior[62];
uint64_t now=1;
void native_hid_input_observed(int index, int rc) { assert(index==6); last=rc; }
void trackStrokes(unsigned, int*, int*, int*) {}
uint64_t mach_absolute_time() { return now; }
void clock_interval_to_deadline(unsigned v, int, uint64_t *deadline) { *deadline=now+v; }
""" + extract(touch,'void publish(unsigned count,','bool snapshot(') + r"""
struct NativeHidInput {
    bool matched=false;
    bool hasEventDriverCached() { return matched; }
    int submitReport(IOBufferMemoryDescriptor* buf) {
        memcpy(prior,packet,sizeof(prior));
        memcpy(packet,buf->data,sizeof(packet));
        return status;
    }
""" + extract(hid,'    uint32_t lastSeq=0;', '    // One finger set') + extract(
    hid,'    void touchSend()', '    // The button driver') + r"""
};
nvt_contact point(unsigned rx,unsigned ry,int id){
    constexpr unsigned maxX=21200,maxY=30000,swapXY=1,flipX=0,flipY=0,fi=0,count=0;
    nvt_contact out[1];
""" + extract(touch, 'uint32_t sx = swapXY ? ry : rx;', '++count;') + r"""
    return out[0];
}
void verify(unsigned slot,int tip,int id,int x,int y,const unsigned char *p=packet) {
    const auto *f=p+1+slot*6;
    assert(p[0]==3 && f[0]==(2|tip) && f[1]==id);
    assert(abs(f[2]+256*f[3]-x)<=2 && abs(f[4]+256*f[5]-y)<=2);
}
int main(){
    NativeHidInput dev;
    gTouchSinkContext=&dev;
    gTouchSink=[](void *p) {static_cast<NativeHidInput*>(p)->touchSend();};
    nvt_contact a[]={point(0,0,5),point(21199,29999,8)};
    publish(1,a);
    assert(native_touch_hid_reports==0);
    dev.matched=true;
    publish(1,a);
    assert(native_touch_hid_reports==1 && packet[61]==1);
    verify(0,1,5,0,0);
    publish(1,a);
    assert(native_touch_hid_reports==1);
    a[0]=point(10600,15000,5);
    publish(1,a);
    assert(native_touch_hid_reports==2);
    verify(0,1,5,16384,16384);
    publish(2,a);
    assert(packet[61]==2);
    verify(0,1,5,16384,16384);
    verify(1,1,8,32767,32767);
    publish(1,a+1);
    assert(packet[61]==2);
    verify(0,1,8,32767,32767);
    verify(1,0,5,16384,16384);
    status=-2;
    publish(0,nullptr);
    assert(last==-2 && cai_touch_metrics[12]==1 && packet[61]==1);
    verify(0,0,8,32767,32767);
    status=0;
    publish(0,nullptr);
    assert(last==0 && cai_touch_metrics[12]==0 && native_touch_hid_reports==6);
    verify(0,0,8,32767,32767);
    publish(0,nullptr);
    assert(native_touch_hid_reports==6);
    puts("PASS: report 3 down, stationary suppression, movement, two fingers, lift, failed release retry and idle");
#if defined(CAIHONG_HID_22G100)
    // A failed lift followed by another press at the same point is two events.
    publish(1,a);
    status=-2;
    publish(0,nullptr);
    unsigned before=native_touch_hid_reports;
    publish(1,a);
    assert(native_touch_hid_reports==before+1 && last==-2);
    verify(0,0,5,16384,16384);
    status=0;
    publish(1,a);
    assert(native_touch_hid_reports==before+3 && last==0 && !cai_touch_metrics[12]);
    assert(prior[61]==1 && packet[61]==1);
    verify(0,0,5,16384,16384,prior);
    verify(0,1,5,16384,16384);
    now+=99;
    publish(1,a);
    assert(native_touch_hid_reports==before+3);
    ++now;
    publish(1,a);
    assert(native_touch_hid_reports==before+4);

    // Failed partial lift. ID 8 keeps moving, ID 5 is reused in another slot.
    publish(2,a);
    status=-2;
    publish(1,a+1);
    assert(last==-2 && packet[61]==2);
    verify(1,0,5,16384,16384);
    nvt_contact b[]={point(0,29999,8),point(21199,0,5)};
    before=native_touch_hid_reports;
    status=0;
    publish(2,b);
    assert(native_touch_hid_reports==before+2 && prior[61]==2 && packet[61]==2);
    verify(0,1,8,0,32767,prior);
    verify(1,0,5,16384,16384,prior);
    verify(0,1,8,0,32767);
    verify(1,1,5,32767,0);
    publish(0,nullptr);
    assert(packet[61]==2);
    verify(0,0,8,0,32767);
    verify(1,0,5,32767,0);

    // No timer or busy loop. TouchProbe repolls idle only while metric 12 is set.
    publish(1,a);
    before=native_touch_hid_reports;
    const auto retries=cai_touch_metrics[13];
    status=-2;
    do {
        publish(0,nullptr);
        assert(native_touch_hid_reports<=before+4);
    } while(cai_touch_metrics[12]);
    assert(native_touch_hid_reports==before+4 && cai_touch_metrics[13]==retries+3);
    // Keep the old up pending even when autonomous idle retries have stopped.
    status=0;
    publish(1,b+1);
    assert(native_touch_hid_reports==before+6 && prior[61]==1 && packet[61]==1);
    verify(0,0,5,16384,16384,prior);
    verify(0,1,5,32767,0);
    // A clean lift followed by ordinary reuse still needs only a single down.
    publish(0,nullptr);
    publish(1,a);
    assert(native_touch_hid_reports==before+8);
    verify(0,1,5,16384,16384);
    publish(0,nullptr);
    puts("PASS: 22G100 same-ID reuse, failed partial lift, live peer motion, 100 ms hold, 3 idle retries");
#endif
}
"""
with tempfile.TemporaryDirectory(dir=here) as tmp:
    exe = Path(tmp)/'check'
    for flags in ([], ['-DCAIHONG_HID_22G100=1']):
        sp.run(['xcrun','clang++','-x','c++','-std=c++17','-Wall','-Wextra','-Werror',*flags,
                '-fsanitize=address,undefined','-I',root/'board/device/package','-','-o',exe],
               text=True, input=cpp,check=True)
        sp.run([exe],check=True)
