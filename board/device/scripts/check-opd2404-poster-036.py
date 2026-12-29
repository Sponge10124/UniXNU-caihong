#!/usr/bin/env python3
"""Offline replay of the 036 bitmap lifetime, inverse sampling and HEIF copy."""
from pathlib import Path
import subprocess
import sys
import tempfile
from opd2404_poster019 import _CONTEXT036

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("use assertions and optionally supply the build directory")
root = Path(__file__).resolve().parents[3]
iris = root / "board/device/drivers/QcomIris"
metal = root / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm"
src = metal.read_text()
assert src.index("opdGalleryPreview036(self, drawTail") < src.index("nm_v2_batch_commit_draw_bundle(_cmdBuf")
assert "_vertexBuffersDirty = posterBinding036;" in src
code = r'''
#include <cassert>
#include <vector>
#include <algorithm>
#include <cstdint>
#include <cstring>
#define OPD_RUNTIME_036 1
#include "OpdTiles017.h"
using namespace vtwire;
''' + _CONTEXT036[_CONTEXT036.index("static unsigned\nopd_active036"): _CONTEXT036.index("static void\nopd_mark036")] + \
    src[src.index("static bool opdGalleryQuad036("):src.index("static __attribute__((noinline)) bool opdGalleryPreview036(")] + r'''
struct View {
    uint64_t base=1, size=0;
    uint32_t format=cc("420v"), planes=2;
    struct Plane { uint64_t width, height, offset, bytesPerRow; } plane[2]{};
};
static void poseLife() {
    auto s=opd_next036(0, 52, 125, 3, true);
    assert(opd_active036(s,52,125)==3 && opd_active036(s,52,1925)==3);
    assert(!opd_active036(s,53,125) && !opd_active036(s,52,124));
    assert(!opd_active036(s,52,1926) && !opd_next036(s,52,139,3,false));
    s=opd_next036(s,52,160,4,true);
    assert(opd_active036(s,52,161)==7);
    assert(opd_active036(opd_next036(s,52,170,3,false),52,180)==7);
    assert(opd_active036(opd_next036(s,52,2500,4,true),52,2500)==4);
    assert(!opd_next036(s,0,10,3,true));
}
static void quads() {
    unsigned corners[]={0,1,2,3};
    const unsigned expected[5][4]={{},{},{3,2,1,0},{1,3,0,2},{2,0,3,1}};
    do {
        for (unsigned pose=1;pose<=4;++pose) {
            unsigned w=pose>=3?1000:707, h=pose>=3?707:1000;
            uint8_t v[192]={}, out[192]={}, original[192];
            for (unsigned i=0;i<4;++i) {
                unsigned c=corners[i];
                float values[6]={float((c&1)*w),float((c>>1)*h),0,1,float(c&1),float(c>>1)};
                memcpy(v+i*48,values,24);
            }
            memcpy(original,v,192);
            unsigned idx[6]={0,1,3,3,2,0};
            for (auto &j : idx) j=std::find(corners,corners+4,j)-corners;
            assert(!opdGalleryQuad036(v,191,idx,w,h,out));
            assert(opdGalleryQuad036(v,192,idx,w,h,out));
            assert(!opdGalleryTurn036(0,w,h,out));
            assert(!opdGalleryTurn036(pose,h,w,out));
            assert(opdGalleryTurn036(pose,w,h,out)==(pose>=2));
            for (unsigned i=0;i<4;++i) {
                float uv[2];
                memcpy(uv,out+48*i+16,8);
                unsigned c=pose==1?corners[i]:expected[pose][corners[i]];
                assert(uv[0]==float(c&1) && uv[1]==float(c>>1));
                assert(!memcmp(v+i*48,out+i*48,16) && !memcmp(v+i*48+24,out+i*48+24,24));
            }
            assert(!memcmp(v,original,192));
            if(pose>=2) assert(!opdGalleryQuad036(out,192,idx,w,h,v));
            memcpy(v,original,192);
            float crop=.5f;
            memcpy(v+16,&crop,4);
            assert(!opdGalleryQuad036(v,192,idx,w,h,out));
            memcpy(v,original,192);
            idx[5]=idx[3];
            assert(!opdGalleryQuad036(v,192,idx,w,h,out));
            idx[5]=UINT32_MAX;
            assert(!opdGalleryQuad036(v,192,idx,w,h,out));
        }
    } while(std::next_permutation(corners,corners+4));
}
static void tiles() {
    uint8_t pkt[128]{}, id[16]{};
    auto size=[](uint8_t *pkt,uint8_t *id,unsigned x,unsigned y,unsigned a,unsigned b){
        Writer wr(pkt,128);
        wr.header(cc("ests"),FlagRequest,id,1);
        wr.s64(cc(",twh"),(int64_t(x)<<32) | y);
        put32(pkt + HeaderBytes + 12, cc("=32s"));
        uint32_t w=0,h=0;
        const bool ok=opdtiles::dimensions(pkt,wr.size(),w,h);
        assert(ok==bool(a) && (!ok || (a==w && b==h)));
    };
    size(pkt,id,120,70,120,96); size(pkt,id,90,128,96,128); size(pkt,id,512,512,512,512);
    size(pkt,id,0,0,512,512); size(pkt,id,0,70,0,0); size(pkt,id,77,128,0,0);
    size(pkt,id,4098,90,0,0);
    View mono;
    mono.format=cc("L008"); mono.planes=1; mono.plane[0]={4,3,2,6}; mono.size=18;
    uint8_t pixels[18]={}, nv[36]={};
    pixels[2]=255; pixels[17]=128;
    assert(opdtiles::crop(mono,{0,0,4,3}) && opdtiles::window036(mono));
    assert(opdtiles::copy(mono,pixels,nv,sizeof nv,6,4));
    assert(nv[0]==235 && nv[1]==16 && nv[23]==126);
    for (unsigned i=24;i<36;i++) assert(nv[i]==128);
    mono.size--;
    assert(!opdtiles::window036(mono));
    mono.format=cc("BGRA"); mono.size=18;
    assert(!opdtiles::crop(mono,{0,0,4,3}));
    constexpr unsigned pitch=2176,height=3000,sz=height*pitch*3/2;
    std::vector<uint8_t> canvas(sz), a(512*512*3/2), b(a.size());
    for (unsigned i=0;i<sz;i++) canvas[i]=uint8_t(i*33+17);
    uint64_t total=0;
    for (unsigned y=0;y<height;y+=512) for(unsigned x=0;x<2120;x+=512) {
        View t;
        t.base=16384;
        t.size=sz;
        t.plane[0]={2120,height,0,pitch};
        t.plane[1]={1060,height/2,pitch*height,pitch};
        assert(opdtiles::crop(t,{x,y,std::min(512u,2120-x),std::min(512u,height-y)}));
        assert(opdtiles::copy(t,canvas.data(),a.data(),a.size(),512,512));
        assert(opdtiles::window036(t));
        assert(t.base>=16384 && t.base-16384+t.size<=sz);
        total+=t.size;
        assert(opdtiles::copy(t,canvas.data()+(t.base-16384),b.data(),b.size(),512,512));
        assert(a==b);
    }
    assert(total < 30ull*sz*60/100);
    printf("Tile mapping request bytes %llu -> %llu (synthetic NV12 canvas)\n",
           30ull*sz,(unsigned long long)total);
}
int main(){ poseLife(); quads(); tiles(); }
'''
with tempfile.TemporaryDirectory() as wd:
    exe = Path(wd) / "check"
    subprocess.run(["xcrun", "--sdk", "macosx", "clang++", "-x", "c++", "-std=c++20",
                    "-O1", "-include", "cstdio", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    "-I", iris, "-I", iris / "kernel", "-", "-o", exe], input=code, text=True, check=True)
    subprocess.run([exe], check=True)
if len(sys.argv) == 2:
    out = Path(sys.argv[1]).resolve()
    metal_bin = (out / "work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal").read_bytes()
    kernel = (out / "kernel.macho").read_bytes()
    assert b"vt-poster036:" in kernel
    vfs = (out / "work/vfs_lookup.c").read_text()
    if b"nm-opd-poster37:" in metal_bin:
        assert b"opd_poster_pose036" not in kernel and b"opd_poster_pose036" not in metal_bin
        assert "opd_mark036" not in vfs
    else:
        assert b"nm-opd-poster36:" in metal_bin and b"opd_poster_pose036" in kernel
        assert "opd_mark036(tag.pose" in vfs
    assert "opdtiles::window036(view)" in (out / "work/tree/build/native-legacy-display/iris33/kernel/VtHost.cpp").read_text()
print("PASS 036 poster lifetime, all 24 vertex orders x 4 poses, crop/UV guards and HEIF windows")
