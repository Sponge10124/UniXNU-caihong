#!/usr/bin/env python3
"""Compare OPD2404 physical axes, 22G100 HID, Metal display rotation.

No device IO. Uses the local upstream snapshots. Models the normal 21200 x
30000 NT36532 range with no optional axis removal. The size regression uses
the actual Darwin 24 calibrator and checks its full-range conversion.
"""
from pathlib import Path
import subprocess as sp
import tempfile

here = Path(__file__).resolve().parent
root = here.parents[2]
board = root / 'board/device/package'
drivers = root / 'drivers/opd2404-src'
touch = (drivers / 'TouchProbe.cpp').read_text()
hid = (drivers / 'NativeHidInput.cpp').read_text()
nvt = (board / 'NvtTouchCore.h').read_text()
up = (root / 'upstream/breezeczz-caihong/package/PadTouchHid.cpp').read_text()
metal = (root / 'metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm').read_text()


def between(src, start, stop):
    i = src.index(start)
    return src[i:src.index(stop, i)]


cpp = r'''
#include <cstdint>
#include <cstddef>
#include <cassert>
#include <cstdio>
#include <algorithm>
#include <cmath>
using NSUInteger = size_t;
''' + between(metal, 'static inline uint8_t nm_v2_resolve_iosurface_rot_mode(',
               '#if defined(__aarch64__)') + r'''
struct Pair { int x, y; };
static Pair physical(const uint8_t *packet) {
    unsigned malformedFrames = 0;
    const uint8_t *p = packet;
    int ids[1], xs[1], ys[1];
    unsigned used = 0, count = 0;
    do {
''' + between(up, 'const unsigned id = p[0] >> 3', '// NT36532 byte 5').replace(
    'return;', 'return {-1,-1};') + r'''
        assert(ids[0]==1 && used==2);
        return {xs[0],ys[0]};
    } while(false);
    return {-1,-1};
}
''' + '\n'.join(x for x in nvt.splitlines() if x.startswith((
    '#define NVT_LONG_AXIS_MAX ', '#define NVT_SHORT_AXIS_MAX '))) + '\n' + between(
    hid, 'static unsigned transformCoordinate(', '// One finger set') + r'''
static Pair mapped(const uint8_t *pt) {
    unsigned pos=0, slot=0, count=0, i=0;
    struct Contact { int slot,tracking_id,x,y; } out[1]{};
''' + between(touch, 'uint32_t maxX = 21200u', 'if (info.abs_x_max') + between(
    touch,'unsigned swapXY = 1u','PE_parse_boot_argn("touch-swap"') + r'''
    do {
''' + between(touch,'uint8_t id = static_cast<uint8_t>(pt[pos] >> 3)', '// Reject out-of-range') + r'''
    if(rx>=maxX || ry>=maxY) return {-1,-1};
    unsigned fi=0;
''' + between(touch, 'uint32_t sx = swapXY ? ry : rx;', '++count;') + r'''
    auto *c=out;
    int native_touch_xs[1],native_touch_ys[1],native_touch_ids[1];
''' + between(touch,'native_touch_xs[i] = c[i].x;', 'native_touch_ids[i] = c[i].tracking_id;') + r'''
    native_touch_ids[i]=c[i].tracking_id;
    int *xs=native_touch_xs,*ys=native_touch_ys,*ids=native_touch_ids;
    unsigned char report[62]={3};
''' + between(hid, 'unsigned x=32767u-transformCoordinate(ys[i],20320);', 'nextIds[slot]=ids[i]') + r'''
    assert(f[0]==3 && f[1]==1 && f[2]+256u*f[3]==x && f[4]+256u*f[5]==y);
    return {int(int64_t(x)*65536/32767),int(int64_t(y)*65536/32767)};
    } while(false);
    return {-1,-1};
}
static Pair test(int rx,int ry,int state=2) {
    uint8_t p[6]={uint8_t(8|state),uint8_t(rx>>8),uint8_t(rx),uint8_t(ry>>8),uint8_t(ry),8};
    Pair a=physical(p), b=mapped(p);
    assert(a.x==ry && a.y==21199-rx && b.x>=0 && b.x<=65536 && b.y>=0 && b.y<=65536);
    return b;
}
static void geometry() {
    auto mode=nm_v2_resolve_iosurface_rot_mode(270,2120,3000,3000,2120);
    assert(mode==3);
    for(int dim=0;dim<2;dim++){
        int len=dim?30000:21200;
        int prev=-1, equal=0, tick[10]{},reversed=0;
        double worst=0;
        for(int i=0;i<len;++i) {
            Pair t=dim?test(10600,i):test(i,15000);
            int v=dim?t.y:t.x;
            if(v<prev) ++reversed;
            if(v==prev) ++equal;
            if(i>=10) assert(v>tick[i%10]);
            tick[i%10]=v;
            prev=v;
            worst=std::max(worst,std::abs(v/65536.0-i/double(len-1))*len/10);
        }
        assert(!reversed && worst<0.25);
        printf("PASS %d axis values: no reversal or full pixel stalls, %d repeated subpixel steps, max %.4f pixels\n",len,equal,worst);
    }
    unsigned offset=0;
    for(unsigned y=0;y<3000;y++) for(unsigned x=0;x<2120;x++){
        unsigned rx=(uint64_t(x)*21199+1059)/2119,ry=(uint64_t(y)*29999+1499)/2999;
        auto p=test(rx,ry);
        size_t px,py;
        nm_v2_rot_map_log_to_phys((int64_t(p.x)*2119+32768)/65536,
            (int64_t(p.y)*2999+32768)/65536,3000,2120,mode,&px,&py);
        if(px!=y || py!=2119-x) ++offset;
    }
    assert(!offset);
    puts("PASS 6360000 logical pixel centres through HID and 270 degree Metal mapping");
}

int main() { geometry(); }
'''
with tempfile.TemporaryDirectory(prefix='opd2404-map-') as tmp:
    exe=Path(tmp)/'mapping'
    sp.run(['xcrun','clang++','-O2','-std=c++17','-Wall','-Werror',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I',board,'-x','c++','-','-o',exe],input=cpp,text=True,check=True)
    sp.run([exe],check=True)
