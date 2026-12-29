#!/usr/bin/env python3
"""Replay a level-zero blit and check the untouched thumbnail on both routes."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("usage: check-opd2404-black-041.py [build-dir]")

root = Path(__file__).resolve().parents[3] / "metal/NativeMetal-fuxi"
metal = (root / "objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm").read_text()
emitter = (root / "cpp/pm4-a740/src/emitter.cpp").read_text()


def extract(start, end, text=metal):
    assert text.count(start) == 1, start
    pos = text.index(start)
    return text[pos:text.index(end, pos)]


# Compile the plugin's actual route predicates and compressed row geometry.
# The CPU models a submitted copy. This does not run Adreno or decode KTX.
program = r"""
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include "native_metal/resource_contract.h"
using BOOL = bool;
using NSUInteger = uint64_t;
constexpr int MTLTextureType2D=2;
#define os_log(...) ((void)0)
"""
program += extract("uint16_t bc_raw_copy_alias_format(", "\n// Format for a byte-exact", emitter)
program += r"""
struct Tex {
    struct { uint64_t size_bytes=188416; } _res;
    struct { unsigned width=900,height=636,pixelFormat=NM_FMT_ASTC_8X8_LDR,
                      mipmapLevelCount=2,textureType=MTLTextureType2D; } _desc;
    uint16_t _nmPixelFormat=NM_FMT_ASTC_8X8_LDR;
    bool _gpuReadOnly=false, _parentTexture=false, _parentBuffer=false;
    unsigned _bytesPerRow=1856, _layerSizeBytes=188416, _layout=NM_LAYOUT_LINEAR,
             _ubwcFlagVa=0, _ubwcPixelVa=0, samples=1;
};
struct Size {unsigned width=900,height=636,depth=1;};
unsigned nm_v2_tex_hw_sample_count(const Tex *t) {return t->samples;}
unsigned nm_v2_map_mtl_pixel_format(uint64_t f) {return f;}
bool nm_v2_is_bc_format(unsigned f) {
    unsigned bw,bh;
    return bc_raw_copy_alias_format(f,bw,bh) != NM_FMT_NONE;
}
// The only positive return value is a whole-layer byte count.
enum : int64_t { Blocks=0, Rejected=-1, Direct=-2 };
int64_t route(Tex *s, Tex *d, unsigned sourceLevel=0, unsigned destinationLevel=0) {
    unsigned sourceSlice=0, destinationSlice=0;
    struct { unsigned x=0,y=0,z=0; } sourceOrigin,destinationOrigin;
    Size sourceSize;
"""
program += extract("    const BOOL isFullLevel0Slice0 =", "            std::vector<NMV2CmdPhysAccess> acc;")
program += r"""
            return sliceBytes;
        }
    }
"""
program += extract("    const BOOL srcDirectOk =", '            nm_v2_diag_logf("copyFromTexture DS/MSAA mismatch')
program += r"""
            return Rejected;
        }
        return Direct;
    }
    return Blocks;
}
void blit(Tex &s, Tex &d, const uint8_t *src, uint8_t *dst) {
    const auto path=route(&s,&d);
    assert(path>=0);
    if (path>0) { memcpy(dst,src,path); return; }
    Size sourceSize;
    unsigned bw=0,bh=0;
    const auto alias=bc_raw_copy_alias_format(s._nmPixelFormat,bw,bh);
    const unsigned bpp=alias==NM_FMT_RG32_UINT?8u:16u;
"""
program += extract("    const uint64_t copyBx = ((uint64_t)sourceSize.width + (uint64_t)bw",
                   "    const uint64_t srcSliceStride =",
                   metal[metal.index('@"copyFromTexture BC origin must be 4x4 aligned"'):
                         metal.index("// GPU Linear -> Linear sub-rect")])
program += r"""
    for (size_t y=0;y<copyBy;++y)
        memcpy(dst+y*d._bytesPerRow,src+y*s._bytesPerRow,rowBytes);
}
int main() {
    // The layout matches compute_linear_mip_layout_with_pitch0 with two
    // ASTC8x8 levels and 64-byte pitches. Use constant-color blocks so a
    // changed thumbnail can be counted at pixel rather than padded size.
    Tex s,d;
    constexpr unsigned p0=1856, p1=960, base=p0*80;
    static_assert(base==148480);
    std::vector<uint8_t> src(s._layerSizeBytes,255),dst(d._layerSizeBytes,255);
    for (unsigned i=0;i<src.size();i+=16) {
        src[i]=dst[i]=0xfc; src[i+1]=dst[i+1]=0xfd;
        if (i<base) memset(src.data()+i+8,0x77,6);
        if (i>=base && i<base+20*p1) memset(src.data()+i+8,0,6);
    }
    const auto clean=dst;
    blit(s,d,src.data(),dst.data());
    for (unsigned y=0;y<80;++y)
        assert(!memcmp(dst.data()+p0*y,src.data()+p0*y,113*16));
    unsigned black=0;
    for (unsigned y=0;y<318;++y) for (unsigned x=0;x<450;++x) {
        unsigned off=base+y/8*p1+x/8*16;
        assert(dst[off]==0xfc && dst[off+1]==0xfd && dst[off+15]==255);
        if (!dst[off+8]) ++black;
    }
    printf("OPD_RUNTIME_041=%d ASTC8x8 mip0 copied, altered black pixels in mip1 %u/143100\n",
           OPD_RUNTIME_041,black);
    assert(black==(OPD_RUNTIME_041?0u:72000u));
    if (OPD_RUNTIME_041)
        assert(!memcmp(dst.data()+base,clean.data()+base,dst.size()-base));
    s._desc.mipmapLevelCount=d._desc.mipmapLevelCount=1;
    s._layerSizeBytes=d._layerSizeBytes=s._res.size_bytes=d._res.size_bytes=151552;
    assert(route(&s,&d)==151552); // keep the standalone fast path
    d._bytesPerRow=1920;
    d._layerSizeBytes=d._res.size_bytes=155648;
    assert(route(&s,&d)==(OPD_RUNTIME_041?Blocks:Rejected));
    if (OPD_RUNTIME_041) {
        dst=clean;
        blit(s,d,src.data(),dst.data());
        for (unsigned y=0;y<80;++y) {
            assert(!memcmp(dst.data()+1920*y,src.data()+p0*y,113*16));
            assert(!memcmp(dst.data()+1920*y+113*16,clean.data()+1920*y+113*16,1920-113*16));
        }
    }
    d=s;
    d._layout=NM_LAYOUT_TILED_6_3;
    assert(route(&s,&d)==(OPD_RUNTIME_041?Blocks:Rejected));
    for (unsigned f : {NM_FMT_ASTC_6X5_LDR, NM_FMT_BC1_RGBA, NM_FMT_ETC2_RGB8}) {
        d=s;
        s._nmPixelFormat=d._nmPixelFormat=f;
        d._parentTexture=true;
        assert(route(&s,&d)==(OPD_RUNTIME_041?Blocks:151552));
        d._parentTexture=false;
        d._parentBuffer=true;
        assert(route(&s,&d)==(OPD_RUNTIME_041?Blocks:151552));
    }
    d=s;
    d._nmPixelFormat=NM_FMT_BGRA8_UNORM;
    assert(route(&s,&d)==Rejected);
    s=d;
    assert(route(&s,&d)==Direct);
    s.samples=d.samples=4;
    assert(route(&s,&d)==151552);
    d.samples=1;
    assert(route(&s,&d)==Rejected);
}
"""

with tempfile.TemporaryDirectory(prefix="opd-black-041-") as tmp:
    for enabled in (0, 1):
        exe = Path(tmp) / f"check-{enabled}"
        subprocess.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++20", "-O1", "-Wall",
                        "-Wextra", "-Werror", "-fsanitize=address,undefined",
                        "-fno-sanitize-recover=all", "-I", root / "schema/include",
                        f"-DOPD_RUNTIME_041={enabled}", "-x", "c++", "-", "-o", exe],
                       input=program, text=True, check=True)
        subprocess.run([exe], check=True)
print("PASS 041 compressed level-zero copy, padding, mixed layouts, views, BGRA and MSAA routes")
if len(sys.argv) == 2:
    plugin = (Path(sys.argv[1]) / "work/metal/out/Plugin.o").read_bytes()
    assert b"nm-opd-block41:" in plugin
    print("PASS 041 staged Metal object contains the compressed copy trace")
