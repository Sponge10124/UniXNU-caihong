#!/usr/bin/env python3
"""Landscape editor snapshot, portrait renderer bounds and the physical read path."""
from pathlib import Path
import tempfile, subprocess as sp, sys
if not __debug__ or len(sys.argv)>2:
    raise SystemExit('Use assertions and an optional output directory')
root=Path(__file__).resolve().parents[3]
mm=(root/'metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm').read_text()
start=mm.index('static inline uint8_t nm_v2_resolve_iosurface_rot_mode(')
src=r"""
#include <cassert>
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <vector>
using NSUInteger = size_t;
""" + mm[start:mm.index('#if defined(__aarch64__)',start)] + r"""
// PREditor host is 1500 x 1060 points. An offscreen renderer can use
// 1060 x 1500. Map only a swapped IOSurface, then read in host axes.
static void check(size_t scale, unsigned raw) {
    const size_t w=1500*scale,h=1060*scale,pitch=((w*4+255)&~size_t(255))/4;
    const auto turn=nm_v2_resolve_iosurface_rot_mode(raw,h,w,w,h);
    assert(turn==(raw==1?1:3));
    const auto direct=nm_v2_resolve_iosurface_rot_mode(raw,w,h,w,h);
    assert(!direct);
    std::vector<uint32_t> pixels(pitch*h, UINT32_MAX);
    for(size_t y=0;y<w;++y) for(size_t x=0;x<h;++x) {
        size_t col,row;
        nm_v2_rot_map_log_to_phys(x,y,w,h,turn,&col,&row);
        assert(col<w && row<h && pixels[row*pitch+col]==UINT32_MAX);
        pixels[row*pitch+col]=y*h+x;
    }
    for(size_t y=0;y<h;++y) for(size_t x=0;x<pitch;++x) {
        if(x>=w) { assert(pixels[y*pitch+x]==UINT32_MAX); continue; }
        size_t col,row;
        nm_v2_rot_map_log_to_phys(x,y,w,h,direct,&col,&row);
        assert(x==col && y==row);
        const size_t expected=turn==3?x*h+(h-1-y):(w-1-x)*h+y;
        assert(pixels[row*pitch+col]==expected);
    }
}
int main() {
    for(unsigned scale=1;scale<=2;++scale) { check(scale,1); check(scale,3); }
    puts("PASS 020 landscape host and portrait renderer, 1x/2x, both orientations and padded rows");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'editor'
    sp.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-O2','-Wall','-Werror',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all','-x','c++','-','-o',exe],
           input=src,text=True,check=True)
    sp.run([exe],check=True)
if len(sys.argv)==2:
    data=(Path(sys.argv[1])/'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal').read_bytes()
    for key in (b'nm-opd-editor20: desc=',b'nm-opd-sample20: cs=',b'nm-opd-shadow20: reject='):
        assert key in data,key
    print('PASS 020 editor plane, display read and shadow diagnostics linked')
