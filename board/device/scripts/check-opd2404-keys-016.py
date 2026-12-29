#!/usr/bin/env python3
"""Exercise the 016 key worker on host fixtures, never on a live PMIC."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv)>2:
    raise SystemExit("Run with assertions and optionally a build directory")
root=Path(__file__).resolve().parents[3]
package=root/'board/device/package'
hid=(root/'drivers/opd2404-src/NativeHidInput.cpp').read_text()
tick=hid[hid.index('static void tick(OSObject *owner,IOTimerEventSource *source) {',hid.index('class NativeHidInput :')):]
assert tick.index('if(self->motion)') < tick.index('if(self->touchOnly)') < tick.index('if(!self->down)opd_buttons_watch_016();') < tick.index('if(!self->down && !hasEventDriver(self,4))')
with tempfile.TemporaryDirectory() as tmp:
    # Only the IOKit/XNU services are mocked. Use the real PMIC command
    # framing, APID lookup, timer logic, debounce and HID delivery retries.
    base=Path(tmp)
    for name in ('IOKit/IOLib.h','IOKit/IODeviceMemory.h','kern/thread.h','kern/clock.h','pexpert/pexpert.h'):
        f=base/name
        f.parent.mkdir(parents=True,exist_ok=True)
        f.touch()
    binary=base/'keys'
    sp.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-Wall','-Wextra','-Werror',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all','-O1',
            '-DCAIHONG_BUTTONS_ONLY=1','-DOPD_KEYS_009=1','-DOPD_RUNTIME_016=1',
            '-I',base,'-I',package,'-x','c++','-','-o',binary],input=r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>
#include "BootResetCore.h"
static uint32_t coreWords[0x3000/4],cfgWords[0x4000/4],obsWords[0x8000/4];
static constexpr int pon=533,gpio=559;
struct IOMemoryMap {
    uint32_t *data;
    unsigned length;
    unsigned getLength(){return length;}
    uintptr_t getVirtualAddress(){return uintptr_t(data);}
    void release(){}
};
constexpr int kIOMapAnywhere=1,kIOMapInhibitCache=2;
struct IODeviceMemory {
    IOMemoryMap view;
    static IODeviceMemory *withRange(uint64_t address,unsigned bytes){
        static IODeviceMemory devices[3]={{{coreWords,sizeof coreWords}},{{cfgWords,sizeof cfgWords}},{{obsWords,sizeof obsWords}}};
        const int slot=address==0xc400000 ? 0 : address==0xc42d000 ? 1 : address==0xc440000 ? 2 : -1;
        assert(slot>=0 && bytes<=devices[slot].view.length);
        return &devices[slot];
    }
    IOMemoryMap *map(int){return &view;}
    void release(){}
};
using event_t=void*;
using thread_t=void*;
using wait_result_t=int;
enum { THREAD_UNINT=0, THREAD_WAITING=1, THREAD_CONTINUE_NULL=0, kMillisecondScale=1000000, KERN_SUCCESS=0 };
static void IOLog(const char *,...){}
static int PE_parse_boot_argn(const char*,unsigned *p,size_t){*p=1;return 1;}
static thread_t current_thread(){return nullptr;}
static void thread_terminate(thread_t){}
static void thread_deallocate(thread_t){}
static unsigned starts;
static int kernel_thread_start(void (*)(void*,int),void*,thread_t*){++starts;return 0;}
static void clock_interval_to_deadline(unsigned ms,unsigned scale,uint64_t *t){
    assert(scale==kMillisecondScale);*t=ms;
}
static event_t waiting;
static uint64_t duration;
static int assert_wait_deadline(event_t event,int type,uint64_t deadline){
    assert(!waiting && type==THREAD_UNINT);
    waiting=event; duration=deadline; return THREAD_WAITING;
}
static unsigned wakes;
static void thread_wakeup(event_t event){
    assert(waiting && event==waiting);
    ++wakes; waiting=nullptr;
}
static void thread_block(int);
#include "CaihongButtons.cpp"
struct Done{};
static unsigned cycle;
static std::vector<unsigned> reports;
static int deliver(void*,uint32_t mask){
    static bool first=true;
    if(first){first=false;return -1;}
    reports.push_back(mask);return 0;
}
static uint32_t &reg(int id,int address){return obsWords[(BR_OBS_APID_STRIDE*id+address)/4];}
static void thread_block(int) {
    assert(waiting==&keyEvent && keyPhase==KeyWaiting);
    if(cycle==760) {
        // Reproduce the stopped 015 heartbeat. Only a wake on this event
        // allows this synthetic clock to continue. No other worker is started.
        assert(opd_key_flow[0]==760 && !opd_key_flow[4]);
        opd_buttons_watch_016();
        assert(!wakes);
        opd_buttons_watch_016();
        assert(!waiting && wakes==1 && starts==1);
    } else {
        if(cycle%100==0 || cycle==761) opd_buttons_watch_016();
        assert(waiting==&keyEvent);
        waiting=nullptr;
    }
    ++cycle;
    // Two bad channels back off to 100 ms after sixteen consecutive errors.
    assert(duration==((cycle==801)?100u:10u));
    if(cycle==810) throw Done{};
    // Recorded 012 transitions 6 -> 2 -> 0, followed by individual volume
    // presses, contact bounce, and a held key during loss of both inputs.
    reg(pon,BR_RDATA0)=cycle>=761 && cycle<=763 ? 0xc0 :
        cycle>=764 && cycle<=765 ? 0x80 : cycle==769 || cycle==772 || cycle==773 ? 0x40 :
        (cycle>=780 && cycle<785) ? 0x80 : 0;
    reg(gpio,BR_RDATA0)=(cycle==776 || cycle==777)?0:1;
    reg(pon,BR_STATUS)=reg(gpio,BR_STATUS)=(cycle>=785 && cycle<=800)?3:1;
}
int main(){
    coreWords[0]=BR_VERSION_V7_MIN;
    coreWords[BR_FEATURES/4]=600;
    coreWords[BR_APID_MAP/4+pon]=(1u<<24)|(0x013u<<8);
    coreWords[BR_APID_MAP/4+gpio]=(1u<<24)|(0x18du<<8);
    sheng_buttons_probe();sheng_buttons_probe();assert(starts==1);
    native_buttons_set_sink(deliver,nullptr);
    opd_buttons_watch_016();assert(!wakes);
    try {pollButtons();assert(false);}catch(Done&){}
    assert(reg(pon,BR_CMD)==br_cmd(BR_OP_EXT_READL,0x10,0));
    assert(reg(gpio,BR_CMD)==br_cmd(BR_OP_EXT_READL,0x10,0));
    assert(opd_key_flow[0]==809 && opd_key_flow[1]==16 && opd_key_flow[2]==16);
    assert(opd_key_flow[3] && opd_key_flow[4]==10 && opd_key_flow[6]==9);
    assert((reports==std::vector<unsigned>{6,2,0,4,0,8,0,2,0}));
    puts("PASS 016 PMIC/APID 533/559, power and volume edges, debounce, delivery retry and bus-loss release");
    for(auto phase:{KeyPon,KeyGpio,KeyDispatch,KeyIdle}){
        keyMark(phase);opd_buttons_watch_016();opd_buttons_watch_016();
        assert(wakes==1);
    }
    keyMark(KeyWaiting);opd_key_flow[0]=UINT32_MAX;opd_buttons_watch_016();
    opd_key_flow[0]=0;opd_buttons_watch_016();
    assert(!keyStalls && wakes==1 && starts==1 && reports.size()==9);
    puts("PASS 016 missed deadline at poll 760, single worker, no MMIO/HID wake, 10/100 ms and rollover");
}
""",text=True,check=True)
    sp.run([binary],check=True)
if len(sys.argv)==2:
    out=Path(sys.argv[1]).resolve()
    objects=out/'work/tree/build/native-legacy-display'
    for file in ('CaihongButtons.o','NativeHidInput.late.o'):
        assert b'_opd_buttons_watch_016' in (objects/file).read_bytes(),file
    assert b'cai-key-watch: phase=' in (out/'kernel.macho').read_bytes()
    print('PASS 016 button worker and HID timer linkage in staged objects, kernel diagnostics')
