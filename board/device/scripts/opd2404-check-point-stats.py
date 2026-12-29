"""Host-only replay of point-mode diagnostics, independent of SPI or IOHID."""
from pathlib import Path
import subprocess
import tempfile

work = Path(__file__).resolve().parent
root = work.parents[2]
touch = (root/'drivers/opd2404-src/TouchProbe.cpp').read_text()
log = (root/'board/device/package/BootLog.c').read_text()
def part(src, first, after):
    i = src.index(first)
    return src[i:src.index(after, i)]

assert touch.count('pointStats.sample(out,count,lastActiveAbs)') == 1
for cause in ('Empty', 'AllFF', 'Sleep'):
    assert f'(PointStats::{cause})' in touch
assert touch.count('health.releaseAfterErrors()) releaseContacts();') == 4
assert 'unsigned reason=PointStats::Error' in touch
assert '!&opd_touch_raw_stats && &native_touch_stroke_count' in log

cpp = r'''
#include <cstdint>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include "NvtTouchCore.h"
static uint64_t boot_mach_ms(uint64_t ticks) {return ticks/19200;}
volatile uint32_t opd_touch_raw_stats[8]{}, opd_gesture_stats[8]{1,8,2,8,4,3,2,1};
''' + part(touch,'struct PointStats {', 'struct Region {') + r'''
static int opd_route_line(char *out, unsigned size, int live) {
    assert(!live);
    return snprintf(out,size,"BB P27 MOVE24 S3 IN3 READ3 DROP0 MISS0 X0 T0 N16 Q4");
}
static char lines[3][180];
static unsigned line;
static void record(const char *fmt, ...) {
    assert(line<3);
    va_list va; va_start(va,fmt);
    int n=vsnprintf(lines[line++], sizeof lines[0], fmt,va);
    va_end(va);
    assert(n>0 && unsigned(n)<sizeof lines[0]);
}
#define printf record
static void diagnostics(){
''' + part(log,'            if (&opd_touch_raw_stats) {','            if (&cai_key_stats)') + r'''
}
#undef printf
int main() {
    PointStats stats;
    nvt_contact a{}, b{};
    a.tracking_id=2;
    b.tracking_id=10;
    nvt_contact p[]={a,b};
    auto sample=[&](unsigned n,unsigned ms){stats.sample(p,n,uint64_t(ms)*19200);};
    stats.release(PointStats::Empty);
    sample(1,1); sample(1,5); // stationary
    ++p[0].x; sample(2,9);
    p[0]=b; p[1].tracking_id=2; p[1].x=1; sample(2,15); // reordered slots
    p[0].y++; sample(1,30); // move one and lift one
    stats.release(PointStats::AllFF); stats.release(PointStats::AllFF); // no retry overcount
    p[1]=p[0]; sample(2,1000); // duplicate ID
    stats.release(PointStats::Error);
    sample(1,3000);stats.release(PointStats::Sleep);
    p[1]=a; sample(2,5000);stats.release(PointStats::Empty);
    sample(1,6000); p[0]=a;sample(1,6200); // unrelated IDs must not inflate the active gap
    stats.release(PointStats::Empty);
    diagnostics();
    assert(line==3);
    assert(!strcmp(lines[0],"INPUT raw d/m/u=8/2/8 gapMs=15 empty=2 ff=1 err=1 sleep=1\n"));
    assert(!strcmp(lines[1],"INPUT evt=1 d/m/u=8/2/8 edge=4/3 cancel=2 err=1\n"));
    assert(!strcmp(lines[2],"INPUT route BB P27 MOVE24 S3 IN3 READ3 DROP0 MISS0 X0 T0 N16 Q4\n"));
    fputs(lines[2],stdout);
    fputs(lines[0],stdout);fputs(lines[1],stdout);
    line=0;
    for(unsigned i=0;i<8;++i)opd_touch_raw_stats[i]=opd_gesture_stats[i]=UINT32_MAX;
    diagnostics(); // both lines still fit the replay buffer
    puts("PASS: ID tracking, motion, reordering, release reasons, retry, active gap and three summary lines");
}
'''
with tempfile.TemporaryDirectory(dir=work) as tmp:
    exe=Path(tmp)/'stats'
    subprocess.run(['xcrun','clang++','-x','c++','-std=c++17','-Wall','-Wextra','-Werror',
                    '-Wno-pointer-bool-conversion','-fsanitize=address,undefined',
                    '-I',root/'board/device/package','-','-o',exe],input=cpp,text=True,check=True)
    subprocess.run([exe],check=True)
