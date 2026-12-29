#!/usr/bin/env python3
"""Run both modes, including real upload/writeback helpers, in a temporary tree."""
from pathlib import Path
import subprocess
import tempfile
import sys

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Run with assertions and an optional built image directory")
rel = Path("metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm")
here = Path(__file__).resolve().parent
root = next(d for d in here.parents if (d/rel).exists())
PRE = r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
using NSUInteger = size_t;
using BOOL = bool;
#define OPD_RUNTIME_024 1
#define OPD_RUNTIME_027 1
enum {NM_FMT_BGRA8_UNORM=8, NM_FMT_BGRA8_UNORM_SRGB=9, NM_FMT_RGBA16_FLOAT=11,
      NM_FMT_YCBCR_P010=13, MTLTextureType2D=2, MTLTextureUsageUnknown=0, MTLTextureUsageRenderTarget=4};
struct Descriptor {
    size_t width, height;
    unsigned rotation, textureType=2, sampleCount=1, mipmapLevelCount=1, arrayLength=1, usage=4;
    bool fb=false;
};
static unsigned nm_v2_desc_rotation(const Descriptor& d) { return d.rotation; }
static bool nm_v2_desc_framebuffer_only(const Descriptor& d) { return d.fb; }
static unsigned nm_v2_bytes_per_pixel(unsigned fmt) { return fmt==NM_FMT_RGBA16_FLOAT ? 8 : 4; }
'''
CASE = r'''
template<bool producer=true> static unsigned mode(Descriptor desc,
        size_t planeWidth,size_t planeHeight,unsigned fmt=NM_FMT_BGRA8_UNORM,
        bool bindBiPlanarYCbCr=false,unsigned plane=0,unsigned planeCount=1,
        unsigned planeRelToSurf=0,int pitchDelta=0,int tailDelta=0) {
    constexpr bool sDisableGpuRotPresent=false, p0PhysAligned=true;
    const size_t bpr=planeWidth*nm_v2_bytes_per_pixel(fmt)+pitchDelta;
    const size_t planeBytes=bpr*planeHeight+tailDelta;
    constexpr unsigned ycbcrFmt=NM_FMT_YCBCR_P010;
    #define getprogname() (producer ? "PosterBoard" : "OtherClient")
    /* DECISION */
    /* ACTIVE */
    #undef getprogname
#if OPD_RUNTIME_030
    if (posterHalf030) {
        assert(!paddedTurn027 && !p0GpuRotEligible && p0RotMode==2);
        assert(activePhysW==desc.width && activePhysH==desc.height);
    }
#endif
    return p0RotMode;
}
template<class T> static void pixels(size_t w, size_t h, unsigned angle) {
    const size_t pitch=(w+63)&~size_t(63), rows=(h+63)&~size_t(63);
    std::vector<T> in(w*h), out(w*h), dst(pitch*rows,~T(0));
    for (size_t i=0;i<in.size();i++) in[i]=T(i+37u);
    const unsigned m=mode({w,h,angle},pitch,rows,sizeof(T)==8?NM_FMT_RGBA16_FLOAT:NM_FMT_BGRA8_UNORM);
    assert(m==2);
    nm_v2_rotate_writeback_plane((uint8_t*)dst.data(),pitch*sizeof(T),w,h,
        (const uint8_t*)in.data(),w*sizeof(T),w,h,sizeof(T),m);
    for(size_t y=0;y<rows;y++) for(size_t x=0;x<pitch;x++)
        assert(dst[y*pitch+x]==((x<w && y<h)?in[w*h-y*w-x-1]:~T(0)));
    nm_v2_rotate_upload_plane((uint8_t*)out.data(),w*sizeof(T),w,h,
        (const uint8_t*)dst.data(),pitch*sizeof(T),w,h,sizeof(T),m);
    assert(in==out);
}
int main() {
    for (size_t w:{2120u,3000u,1060u,1500u,707u,1000u}) {
        size_t h=w==2120?3000:w==3000?2120:w==1060?1500:w==1500?1060:w==707?1000:707;
        const auto pw=(w+63)&~size_t(63),ph=(h+63)&~size_t(63);
        assert(mode({w,h,0},pw,ph)==0 && mode({w,h,0},w,h)==0);
        assert(mode({w,h,1},ph,pw)==1 && mode({w,h,3},ph,pw)==3);
        for(unsigned raw: {2u,180u}) {
            Descriptor d{w,h,raw};
            assert(mode(d,w,h)==2 && mode<false>(d,pw,ph)==0);
            assert(mode(d,pw,ph)==(OPD_RUNTIME_030?2:0));
            assert(mode(d,pw-1,ph)==0 && mode(d,pw,ph-1)==0);
            assert(mode(d,pw,ph,8,true)==0 && mode(d,pw,ph,8,false,1)==0);
            assert(mode(d,pw,ph,8,false,0,2)==0 && mode(d,pw,ph,8,false,0,1,8)==0);
            assert(mode(d,pw,ph,8,false,0,1,0,16)==0 && mode(d,pw,ph,8,false,0,1,0,0,-1)==0);
            d.fb=true;
            assert(mode(d,pw,ph)==0);
        }
#if OPD_RUNTIME_030
        pixels<uint32_t>(w,h,2); pixels<uint64_t>(w,h,180);
        for (unsigned r=0;r<=360;r++) assert(opdRawClass030(r)<5);
        assert(opdRawClass030(0)!=opdRawClass030(180));
        assert(mode({640,360,2},640,384)==0);
#endif
    }
}
'''
with tempfile.TemporaryDirectory(prefix="poster030-") as d:
    tmp = Path(d)
    source = (root/rel).read_text()
    def section(lo,hi):
        i=source.index(lo)
        return source[i:source.index(hi,i)]
    helpers = "#if OPD_RUNTIME_030\n" + section("// A half-turn preserves aspect.", "// Only full-size linear BGRA snapshots")
    helpers = helpers[:helpers.rindex("#if OPD_RUNTIME_020")]
    decision = section("    const NSUInteger rawDescRot = nm_v2_desc_rotation(desc);", "    if (p0RotMode != 0u)")
    active = section("    const BOOL rawDescFbOnly = nm_v2_desc_framebuffer_only(desc);","    if (p0RotMode != 0u)")
    assert "opdHalfPlane030" in decision and "posterHalf030" in active
    assert "planeHeight:activePhysH" in source and "physWidth:(p0RotMode ? activePhysW" in source
    code = PRE+helpers+CASE.replace("/* DECISION */",decision).replace("/* ACTIVE */",active)
    for flag in (0,1):
        subprocess.run(["xcrun","--sdk","macosx","clang++","-std=c++20","-O2",
                        "-fsanitize=address,undefined","-fno-sanitize-recover=all",
                        f"-DOPD_RUNTIME_030={flag}","-x","c++","-","-o",tmp/"test"],
                       check=True,text=True,input=code)
        subprocess.run([tmp/"test"], check=True)
    print("PASS 030 reproduces 029 ignored padded half-turn; verifies explicit 180 only, six sizes, BGRA/FP16 stride and padding")
if len(sys.argv)==2:
    lib=Path(sys.argv[1])/"work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal"
    assert b"nm-opd-half30: w=" in lib.read_bytes()
    print("PASS 030 linked poster half-turn marker")
