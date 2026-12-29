from pathlib import Path
import subprocess as sp, tempfile
work=Path(__file__).resolve().parent
root=work.parents[2]
src=(root/'drivers/opd2404-src/TouchProbe.cpp').read_text()
log=(root/'board/device/package/BootLog.c').read_text()
def piece(src,a,b):
    i=src.index(a)
    return src[i:src.index(b,i)]
cpp=r'''
#include "NvtTouchCore.h"
#include <cassert>
#include <cstdio>
#include <cstring>
uint64_t boot_mach_ms(uint64_t t){return t/19200;}
volatile uint32_t opd_touch_draw_stats[8],opd_touch_raw_stats[8],native_legacy_swapstat[16];
uint32_t opd2404_vblank_stats[6];
''' + piece(src,'struct PointStats {','struct Region {')+piece(src,'struct DrawStats {','bool mapRegion(')+r'''
int main(){
 PointStats raw;
 DrawStats draw;
 nvt_contact p[2]{};
 p[0].tracking_id=2;p[1].tracking_id=5;
 auto sample=[&](unsigned n,unsigned t){
    draw.sample(n?p:nullptr,n,raw,t*19200ULL);
    if(n)raw.sample(p,n,t*19200ULL);else raw.release(PointStats::Empty);
 };
 sample(0,0);
 native_legacy_swapstat[0]=0xfffffffeu;
 sample(1,10);
 p[0].x=15240;
 native_legacy_swapstat[0]=1;native_legacy_swapstat[7]=2;
 sample(2,22);
 p[1].y=10160;
 nvt_contact q=p[0]; p[0]=p[1];p[1]=q;
 sample(2,30);
 opd2404_vblank_stats[3]=10;opd2404_vblank_stats[5]=5;native_legacy_swapstat[11]=2;
 sample(0,60);
 native_legacy_swapstat[0]=10;native_legacy_swapstat[7]=12;opd2404_vblank_stats[3]=90;
 sample(0,300);
 sample(1,400);
 p[0].tracking_id=8;p[0].y=0;
 sample(1,410);
 sample(0,450);
 const unsigned expected[]={2,100,2560,3,2,2,10,5};
 for(unsigned i=0;i<8;++i)assert(opd_touch_draw_stats[i]==expected[i]);
''' + piece(log,'            if (&opd_touch_draw_stats) {','            if (&opd_touch_raw_stats) {') +r'''
}
'''
with tempfile.TemporaryDirectory(dir=work) as t:
    exe=Path(t)/'draw'
    sp.run(['xcrun','clang++','-std=c++17','-Wall','-Wextra','-Werror','-Wno-pointer-bool-conversion','-fsanitize=address,undefined','-I',root/'board/device/package','-x','c++','-','-o',exe],text=True,input=cpp,check=True)
    assert sp.check_output([exe],text=True)=='INPUT draw g=2 ms=100 px=2560 acc=3 copy=2 ret=2 hw/sw=10/5\n'
print('PASS active windows, motion, reordered IDs, idle gap, counter wrap and hardware/software notify')
