#!/usr/bin/env python3
"""Replay CoreBrightness fades and PM races without opening a device."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) != 2:
    raise SystemExit("usage: python3 check-opd2404-sleep-017.py <build-directory>")

drivers = Path(__file__).resolve().parents[3] / "drivers/opd2404-src"
service = (drivers / "PadBacklightService.cpp").read_text()
backlight = (drivers / "PadBacklight.cpp").read_text()


def part(source, start, end):
    begin = source.index(start)
    return source[begin:source.index(end, begin)]


# Compile the production request queue, timer, LUT, PM-locked write and
# interpolation together. Replace only the clock, IO objects and bus transfers.
program = r"""
#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
constexpr uint64_t NSEC_PER_MSEC = 1000000;
uint64_t clockMs;
uint64_t mach_absolute_time(){return clockMs*NSEC_PER_MSEC;}
void nanoseconds_to_absolutetime(uint64_t nanos,uint64_t *ticks){*ticks=nanos;}
void IOLog(const char *,...){}
struct OSObject {};
struct IOTimerEventSource {
    uint64_t due=0;
    void setTimeoutMS(unsigned ms){due=clockMs+ms;}
    void cancelTimeout(){due=0;}
};
volatile int32_t opd2404_backlight_service_stats[8]{};
extern volatile uint32_t opd2404_backlight_power_epoch __attribute__((weak_import));
struct IOLock {bool held=false;} bus;
IOLock *ensureLock(){return &bus;}
bool cycleAtLock, panelOff, restoreNeeded;
void IOLockLock(IOLock *lock) {
    assert(!lock->held);
    if(cycleAtLock){opd2404_backlight_power_epoch+=2;cycleAtLock=false;}
    lock->held=true;
}
void IOLockUnlock(IOLock *lock){assert(lock->held);lock->held=false;}
struct Handoff {int result;unsigned on,sleeps,wakes,sets,pending;} handoff;
unsigned sleeps,wakes,levelSets;
enum OpKind {kOpSetHwLevel};
std::vector<unsigned> writes;
int executeOp(Handoff&,OpKind,unsigned hw,int32_t*) {
    assert(bus.held && hw <= 2047);
    writes.push_back(hw);
    return 0;
}
""" + part(backlight, "static int setHardwareLevel(", 'extern "C" int opd2404_backlight_get_hw_level(') + \
    part(service, "constexpr uint32_t kMinNits", "} // namespace") + \
    part(service, "static constexpr uint64_t caiServiceOwns", 'extern "C" { unsigned cai_bl_calls') + r"""
struct PadBacklightService: OSObject {
    void publishLevel(unsigned){}
""" + part(service, "IOTimerEventSource *fadeTimer", "static inline const OSMetaClass") + \
    part(service, "bool applyHardwareLevel(", "public:\n    bool startBacklightService") + r"""
    IOTimerEventSource timer;
    PadBacklightService(unsigned initial){
        fadeTimer=&timer;
        level=from=to=initial;
        continuousGapAbs=24*NSEC_PER_MSEC;
        clockMs=1000;
        gRequest=0;
        lastPowerEpoch=opd2404_backlight_power_epoch=0x81234567u;
        panelOff=cycleAtLock=false;
        writes.clear();
    }
    void set(unsigned target,unsigned ms=0){
        assert(caiQueueBrightness(&gRequest,1,target,ms));
        requestFired(this,nullptr);
    }
    void advance(unsigned ms){
        uint64_t end=clockMs+ms;
        while(timer.due && timer.due<=end){
            assert(timer.due>clockMs);
            clockMs=timer.due;
            timer.due=0;
            fadeStep(this,&timer);
        }
        clockMs=end;
    }
};
volatile uint32_t opd2404_backlight_power_epoch=0;
unsigned calibration(const char *key){
""" + part(service, "// Product minimum", "for (const auto &f : kFields)") + r"""
    for(const auto &f:kFields) if(!std::strcmp(f.key,key)) return f.val16;
    assert(false);return 0;
}
int main() {
    assert(hardwareToSlider(sliderToHardware(1))==1);
    assert(calibration("lMinProduct")==2u<<16 && calibration("lMaxProduct")==600u<<16);
    assert(levelForNits(calibration("lMinProduct"))==135 && sliderToHardware(1)==135);
    PadBacklightService dim(135);
    dim.set(0);
#if defined(OPD_RUNTIME_017)
    constexpr uint64_t ms=NSEC_PER_MSEC;
    assert(writes.empty() && dim.timer.due && dim.period==180*ms);
    for(int j=0;j<11;++j){dim.advance(16);dim.set(0);}
    assert(dim.startTime==1000*ms && dim.level>0);
    dim.advance(8);
    assert(dim.level==0 && !dim.timer.due && writes.size()>=12);
    for(size_t i=1;i<writes.size();++i) assert(writes[i]<writes[i-1]);
    assert(calibration("lMinPanel")==nitsForLevel(1));
    PadBacklightService subMin(135);
    for(unsigned i=12;i>0;--i){
        auto nits=calibration("lMinProduct")*(i-1)/12;
        subMin.set(levelForNits(nits));
        subMin.advance(16);
    }
    assert(writes.size()>=12 && !subMin.level && !subMin.timer.due);
    for(size_t i=1;i<writes.size();++i) assert(writes[i]<writes[i-1]);
    for(unsigned initial=1;initial<=2047;++initial){
        unsigned previous=initial;
        for(unsigned elapsed=0;elapsed<=5000;elapsed+=20){
            unsigned hw=caiSleepStep(initial,ms*elapsed,ms*5000);
            assert(hw<=previous && (hw==0)==(elapsed==5000));
            previous=hw;
        }
    }
    assert(caiSleepStep(1919,90*ms,180*ms)>1400);
    PadBacklightService explicitFade(1919);
    explicitFade.set(0,185);
    explicitFade.advance(80);
    assert(explicitFade.level>0 && explicitFade.level<1919);
    explicitFade.set(0,40);
    explicitFade.advance(40);
    assert(!explicitFade.level && !explicitFade.timer.due);
    PadBacklightService late(1069);
    late.set(0,185);
    clockMs+=202;
    late.set(0);
    assert(!late.timer.due && !late.level);
    PadBacklightService native(1100);
    for(unsigned v:{1070u,900u,700u,500u,0u}){
        native.set(v);
        native.advance(16);
    }
    assert(!native.level && !native.timer.due);
    assert(!caiQueueBrightness(&gRequest,3,1900,0));
    assert(!caiQueueBrightness(&gRequest,5,1900,0));
    puts("PASS 017 low-light fade, repeated zeros, all 2047 levels, native dimming and deadlines");
    PadBacklightService race(135);
    assert(caiQueueBrightness(&gRequest,1,0,0));
    opd2404_backlight_power_epoch+=2;
    race.requestFired(&race,nullptr);
    assert(writes.empty() && !race.timer.due);
    race.set(0);
    writes.clear();
    ++opd2404_backlight_power_epoch;
    race.advance(16);
    assert(writes.empty() && !race.timer.due);
    PadBacklightService cycle(1069);
    cycle.set(0);
    cycleAtLock=true;
    cycle.advance(8);
    assert(!cycleAtLock && writes.empty() && !bus.held && !cycle.timer.due);
    assert(opd2404_backlight_service_stats[5]==-ECANCELED);
    panelOff=true;
    assert(opd2404_backlight_set_sleep_level(123,opd2404_backlight_power_epoch)==-ECANCELED);
    assert(writes.empty() && !bus.held);
    PadBacklightService cancel(1069);
    cancel.set(0); cancel.advance(16); cancel.set(1100); cancel.advance(200);
    assert(cancel.level==1100 && writes.back()==1100 && !cancel.timer.due);
    puts("PASS 017 stale queued requests, timer invalidation, sleep/wake under bus lock, cancellation");
#else
    assert(calibration("lMinPanel")==calibration("lMinProduct"));
    assert(!dim.level && !dim.timer.due && writes.size()==1);
    puts("PASS 016 control reproduced instant cutoff at hardware level 135");
#endif
    PadBacklightService wake(0);
    wake.set(1069);
    wake.advance(88);
    assert(wake.level==1069*88/180);
    wake.advance(100);
    assert(!wake.timer.due && wake.level==1069);
}
"""


def replay():
    with tempfile.TemporaryDirectory() as tmp:
        binary = Path(tmp) / "fade"
        for defines in ([], ["-DOPD_RUNTIME_017=1"]):
            subprocess.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++17",
                            "-Wall", "-Wextra", "-Werror", "-O1",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            *defines, "-x", "c++", "-", "-o", binary],
                           input=program, text=True, check=True)
            subprocess.run([binary], check=True)


if __name__ == "__main__":
    replay()
    out = Path(sys.argv[1]).resolve()
    objects = out / "work/tree/build/native-legacy-display"
    for name in ("PadBacklight.o", "PadBacklightService.late.o"):
        assert b"_opd2404_backlight_set_sleep_level" in (objects / name).read_bytes(), name
    assert b"cai-sleep17: from=" in (out / "kernel.macho").read_bytes()
    print("PASS 017 sleep fade compiled into the board objects and kernel")
