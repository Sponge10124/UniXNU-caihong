#!/usr/bin/env python3
"""Run the production PM and VSync handlers on a fake work loop. Optional packaged build directory."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path
from unittest.mock import patch

if not __debug__ or len(sys.argv)>2:
    raise SystemExit("usage: python3 check-opd2404-idle-018.py [build-directory]")
ROOT = Path(__file__).resolve().parents[3]
source = (ROOT/'drivers/opd2404-src/NativeLegacyDisplay.cpp').read_text()


def part(start,end):
    pos=source.index(start)
    return source[pos:source.index(end,pos)]


program = r"""
#include <cassert>
#include <cstdio>
#include <cstdint>
#define OPD2404_DIRECT_GOP 1
#define PAD_BACKLIGHT_PM 1
struct OSObject {};
using IOService=OSObject;
using IOReturn=int;
constexpr int kIOReturnNotReady=-1,kIOReturnSuccess=0,kIOReturnUnsupported=-2;
struct WorkLoop {
  template<typename F> int runAction(F action,OSObject* o,void *arg){
    return action(o,arg,nullptr,nullptr,nullptr);
  }
} loop;
struct IOTimerEventSource {
    uint64_t due=0;
    void cancelTimeout(){due=0;}
    void wakeAtTime(uint64_t t){due=t;}
};
struct OriginalLegacyStateRequest {unsigned a,on,b,c,d,e;};
static uint64_t tick=100000;
uint64_t mach_absolute_time(){return tick;}
uint64_t mach_continuous_time(){return tick;}
unsigned opd2404_vblank_stats[6]={};
void IOLog(const char*,...){}
void native_legacy_pm_observed(int,int,unsigned long){}
void native_legacy_vsync_observed(int,int){}
void native_legacy_vsync_notify(void*,uint64_t,uint64_t,uint64_t);
void opd2404_register_gop_power_fn(int (*)(void *,unsigned long)){}
void opd2404_note_gop_power_request(unsigned long){}
void opd2404_gop_set_asleep(bool){}
void opd2404_gop_bump_wake_gen(){}
bool failLED=false;
bool opd2404_backlight_power(bool on){return !on || !failLED;}
bool opd2404_backlight_power_restore(bool){return true;}
""" + part('namespace cai_timing {','enum Index { Reche') + r"""
enum {Software,Hardware};
void note(unsigned){}
}
struct NativeLegacyDisplay:OSObject {
    IOTimerEventSource mockTimer;
    IOTimerEventSource *vsyncTimer=&mockTimer;
    WorkLoop* getWorkLoop(){return &loop;}
    unsigned vsyncHz=120,padActivePanelHz=120;
    uint64_t vsyncNext=0,vsyncInterval=100,padLastNotify=0,padLastHwNotify=0;
    uint64_t caiPanelPeriod(){return vsyncInterval;}
    bool logicalPM=true,primary=true,bootMapping=true;
    bool clients=true,irq=false,vsyncArmed=false,padBlanked=false,padDcsAsleep=false;
    bool padChangingMode=false,transferred=false,padPending=false,padTimedRequest=false,
         padActiveRequest=false,gpuRequest=false,latchRequest=false,fenceSince=false,
         wbWaitSince=false,padWbArmed=false,padWbBusy=false,padWbDeferredKick=false,queue=false;
    bool failBlank=false,failFamily=false,failStandby=false,nestedSleep=false;
    bool vsyncWanted() const{return clients;}
    bool pendingSwapRequest(){return queue;}
    void padArmVblank(){irq=!padBlanked && (padPending || padTimedRequest || (vsyncTimer && clients));}
    void kickSwapQueue(){armVsync();}
    void setLegacyActualPowerState(unsigned){}
    bool padBlankForSleep(){if(failBlank)return false;padBlanked=true;padArmVblank();return true;}
    bool padPanelStandby(bool v){if(failStandby)return false;padDcsAsleep=v;return true;}
    int applyStateRequest(OriginalLegacyStateRequest*,bool){return failFamily?-8:0;}
    int power(unsigned n){return setAPIPowerState(n,nullptr);}
    void fire(){tick=mockTimer.due?mockTimer.due:tick+vsyncInterval;mockTimer.due=0;vsyncTick();}
""" + part('void caiSendVblank(', 'void padHandleVblankWork(') + \
    part('#if defined(OPD_RUNTIME_018) && OPD_RUNTIME_018\n    // Serialized', '    void startVsync()') + \
    part('    static __attribute__((minsize)) int padApiPowerTrampoline','    IOReturn setPowerState(').replace(' override','') + r"""
};
void native_legacy_vsync_notify(void* p,uint64_t,uint64_t,uint64_t) {
    auto *d=static_cast<NativeLegacyDisplay*>(p);
    if (d->nestedSleep) {d->nestedSleep=false;assert(d->power(0)==0);}
}
int main(){
    assert(cai_timing::period(100,0)==100 && cai_timing::reached(1,1,1));
    assert(cai_timing::paired(tick,tick,100,tick-5,tick-10,1,1));
    using D=NativeLegacyDisplay;
    D d;
    d.armVsync();assert(d.irq && d.vsyncArmed);
    d.caiSendVblank(tick,tick);assert(opd2404_vblank_stats[3]==1);
    d.fire();assert(!opd2404_vblank_stats[5]);
    d.fire();assert(opd2404_vblank_stats[5]==1);
    assert(d.power(0)==0 && !d.irq && d.padDcsAsleep && d.padBlanked);
    auto old=opd2404_vblank_stats[5];
#if OPD_RUNTIME_018
    assert(!d.vsyncArmed && !d.mockTimer.due);
    for(int i=0;i<120;++i){d.kickSwapQueue();d.fire();}
    assert(!d.vsyncArmed && !d.mockTimer.due && old==opd2404_vblank_stats[5]);
    assert(!d.power(1) && d.vsyncArmed && d.irq);
    d.fire();assert(opd2404_vblank_stats[5]==old+1);
    d.nestedSleep=true; d.fire();assert(!d.vsyncArmed && !d.mockTimer.due);
    d.clients=false;assert(!d.power(1) && !d.vsyncArmed && !d.irq);
    d.clients=true;d.armVsync();assert(d.vsyncArmed);
    for (auto flag:{&D::transferred,&D::padPending,&D::padTimedRequest,&D::padActiveRequest,
                   &D::gpuRequest,&D::latchRequest,&D::fenceSince,&D::wbWaitSince,
                   &D::padWbArmed,&D::padWbBusy,&D::padWbDeferredKick,&D::queue,&D::padChangingMode}){
        D x; x.armVsync();x.*flag=true;
        assert(!x.power(0) && x.vsyncArmed && x.mockTimer.due);
        x.fire();assert(x.vsyncArmed);
        x.*flag=false;x.fire();assert(!x.vsyncArmed && !x.mockTimer.due);
        assert(!x.power(1) && x.irq && x.vsyncArmed);
    }
    for(auto flag:{&D::failFamily,&D::failStandby,&D::failBlank}){
        D x;x.armVsync();x.*flag=true;
        assert(x.power(0)!=0 && !x.padBlanked && !x.padDcsAsleep && x.irq && x.vsyncArmed);
    }
    assert(!d.power(0));
    failLED=true;assert(d.power(1)!=0 && !d.irq && !d.vsyncArmed);
    failLED=false;assert(!d.power(1) && d.irq && d.vsyncArmed);
    for(int i=0;i<512;++i){
        assert(!d.power(0) && !d.vsyncArmed);
        assert(!d.power(1) && d.vsyncArmed && d.mockTimer.due==tick+d.vsyncInterval);
        d.fire();
    }
    puts("PASS 018 standby, 13 drain conditions, nested PM, rollback and 512 wakes");
#else
    for(int i=0;i<120;++i)d.fire();
    assert(opd2404_vblank_stats[5]==old+120);
    D x;x.armVsync();x.failFamily=true;
    assert(x.power(0)!=0 && !x.padBlanked && !x.irq);
    puts("PASS 017 replay reproduced blanked watchdog ticks and missing IRQ on PM refusal");
#endif
}
"""


def replay(body, flags):
    with tempfile.TemporaryDirectory() as directory:
        binary=Path(directory)/'replay'
        subprocess.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-include','initializer_list',
                        *flags,'-x','c++','-','-o',binary],input=body,text=True,check=True)
        subprocess.run([binary],check=True)


flags=['-DOPD_RUNTIME_018=1']
replay(program,[])
replay(program,flags)
fixture = Path(__file__).with_name('check-opd2404-sleep-017.py')
with patch.object(sys,'argv',[str(fixture),'.']):
    backlight=runpy.run_path(str(fixture))['program'].split('int main() {',1)[0]
backlight += r"""
int main(){
    constexpr uint64_t ms=NSEC_PER_MSEC;
    assert(hardwareToSlider(sliderToHardware(1))==1);
    PadBacklightService stale(1425);
    opd2404_backlight_power_epoch+=2;restoreNeeded=true;
    stale.set(0);stale.advance(200);
    bool relit=false;
    for(auto w:writes)relit|=w!=0;
    PadBacklightService wake(0);restoreNeeded=true;
    wake.set(1425);
    wake.advance(16);wake.set(1425);
#if OPD_RUNTIME_018
    assert(!relit && wake.level>0 && wake.level<1425 && wake.timer.due);
    for(int i=0;i<10;++i){wake.advance(16);wake.set(1425);}
    assert(wake.timer.due && wake.startTime==1000*ms);
    wake.advance(8);assert(!wake.timer.due && wake.level==1425);
    for(size_t i=1;i<writes.size();++i)assert(writes[i]>=writes[i-1]);
    PadBacklightService one(135);
    opd2404_backlight_power_epoch+=2;restoreNeeded=true;
    one.set(1919);one.advance(88);
    assert(one.from==0 && one.level==caiSleepStep(1919,92*ms,180*ms));
    one.advance(100);assert(one.level==1919 && !one.timer.due);
    PadBacklightService race(0);restoreNeeded=false;
    race.set(1425);cycleAtLock=true;race.advance(16);
    assert(!cycleAtLock && !race.timer.due && !bus.held && writes.empty());
    PadBacklightService crossing(0);
    assert(caiQueueBrightness(&gRequest,1,1425,0));
    opd2404_backlight_power_epoch+=2;restoreNeeded=true;
    crossing.requestFired(&crossing,nullptr);crossing.advance(200);
    assert(writes.empty() && !crossing.timer.due);
    assert(caiQueueBrightness(&gRequest,1,1425,0));
    ++opd2404_backlight_power_epoch;
    crossing.requestFired(&crossing,nullptr);crossing.advance(200);
    assert(crossing.level==1425 && !crossing.timer.due);
    PadBacklightService native(1425);restoreNeeded=false;
    native.set(1425);native.advance(16);native.set(1069);
    assert(native.level==1247);native.advance(8);assert(native.level==1069);
    native.advance(8);native.set(0);native.advance(16);
    assert(!native.level && !native.timer.due);
    PadBacklightService retry(0);
    panelOff=true;retry.set(1024);retry.advance(16);
    assert(writes.empty() && !retry.timer.due);
    panelOff=false;restoreNeeded=true;++opd2404_backlight_power_epoch;
    retry.set(1024);retry.advance(190);assert(retry.level==1024);
    puts("PASS 018 dark wake, duplicate target, bus race, native midpoint, generation and single wake");
#else
    (void)ms;
    assert(relit && wake.level==1425 && !wake.timer.due);
    puts("PASS 017 reproduced stale dark-wake relight and 16ms duplicate jump");
#endif
}
"""
for opts in ([],flags):
    replay(backlight,['-DOPD_RUNTIME_017=1',*opts])
if len(sys.argv)==2:
    root=Path(sys.argv[1])
    for f in [root/'work/tree/build/native-legacy-display/NativeLegacyDisplay.o',root/'kernel.macho']:
        assert b'cai-idle18: blank=' in f.read_bytes(),f
    for name in ('PadBacklight.o','PadBacklightService.late.o'):
        assert b'_opd2404_backlight_dark_wake' in (root/'work/tree/build/native-legacy-display'/name).read_bytes(),name
    print('PASS 018 display object and kernel contain idle diagnostics')
