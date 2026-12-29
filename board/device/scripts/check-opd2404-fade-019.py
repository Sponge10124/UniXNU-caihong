#!/usr/bin/env python3
"""Reproduce low-light wake flashes and missed deadlines with the actual KTZ ramp."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path
from unittest.mock import patch

if not __debug__ or len(sys.argv)>2:
    raise SystemExit('Use assertions and optionally a staged directory')
fixture = Path(__file__).with_name('check-opd2404-sleep-017.py')
with patch.object(sys,'argv',[str(fixture),'.']):
    logic=runpy.run_path(str(fixture))['program'].split('int main() {',1)[0]
logic=logic.replace('writes.push_back(hw);','writes.push_back(hw);clockMs+=ioCost;')
logic=logic.replace('bool cycleAtLock,','unsigned ioCost; bool cycleAtLock,')
logic+=r"""
int main(){
    constexpr uint64_t ms=NSEC_PER_MSEC;
    assert(hardwareToSlider(sliderToHardware(1))==1 && calibration("lMinProduct")==2u<<16);
    PadBacklightService low(0);
    low.set(135);
#if OPD_RUNTIME_019
    assert(low.level==0 && low.timer.due);
    low.advance(90);assert(low.level>0 && low.level<135);
    low.advance(90);assert(low.level==135 && !low.timer.due);
#else
    assert(low.level==135 && !low.timer.due);
#endif
    PadBacklightService burst(0);
    for(unsigned i=0;i<16;++i){burst.set(500+80*i);burst.advance(4);}
#if OPD_RUNTIME_019
    assert(burst.startTime==1000*ms && burst.level>0 && burst.level<1700);
    burst.advance(116);
    assert(!burst.timer.due && burst.level==1700);
    for(unsigned i=1;i<writes.size();i++)assert(writes[i]>=writes[i-1]);
    PadBacklightService timed(0);
    for(unsigned i=0;i<23;++i){timed.set(1450,180);timed.advance(8);}
    assert(timed.level==1450 && !timed.timer.due);
    PadBacklightService reclose(0);
    reclose.set(1700);reclose.advance(24); reclose.set(0);
    auto mid=reclose.level;
    reclose.advance(90);assert(reclose.level<=mid);
    reclose.advance(90);assert(reclose.level==0 && !reclose.timer.due);
    PadBacklightService race(0);
    race.set(1500);race.advance(32);writes.clear();
    ++opd2404_backlight_power_epoch;race.advance(200);assert(writes.empty());
    PadBacklightService bus(0);
    bus.set(1440);ioCost=3;bus.advance(8);
    assert(bus.timer.due==1016);
    ioCost=0;
    assert(caiNextTick019(176*ms,180*ms)==4);
    assert(caiNextTick019(187*ms,180*ms)==1);
    for(unsigned a=0;a<=1919;++a){
        unsigned prev=0;
        for(unsigned b=0;b<=1919;b+=13){
            unsigned x=caiMidpoint019(a,b);
            assert(x==caiMidpoint019(b,a) && x>=prev);
            assert((a<=x && x<=b)||(b<=x && x<=a));
            prev=x;
        }
    }
    assert(caiMidpoint019(1919,135)>1200);
    PadBacklightService coarse(1919);
    coarse.set(1919);coarse.advance(16);coarse.set(135);
    assert(coarse.level==caiMidpoint019(1919,135));
    coarse.advance(8);assert(coarse.level==135);
    puts("PASS 019 low light, retarget, duplicate, epoch, two-bus deadlines and calibrated midpoints");
#else
    (void)ms;
    assert(!burst.level && burst.startTime==1060*ms);
    puts("PASS 018 control reproduces immediate low-light wake and stalled rising stream");
#endif
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'fade'
    for version in [0,1]:
        subprocess.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-DOPD_RUNTIME_017=1',
                        '-DOPD_RUNTIME_018=1',f'-DOPD_RUNTIME_019={version}','-x','c++','-','-o',exe],
                       input=logic,text=True,check=True)
        subprocess.run([exe],check=True)
if len(sys.argv)==2:
    out=Path(sys.argv[1])
    for binary in (out/'kernel.macho',out/'work/tree/build/native-legacy-display/PadBacklightService.late.o'):
        assert b'cai-ramp19:' in binary.read_bytes(),binary
    print("PASS 019 backlight in board and kernel")
