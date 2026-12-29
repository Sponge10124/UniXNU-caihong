#!/usr/bin/env python3
"""Use the device's observed geometry with the real Adreno descriptor packer."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv)>2:
    raise SystemExit("usage: check-opd2404-gallerybind-030.py [build-dir]")
here = Path(__file__).resolve()
root = next(x for x in here.parents if (x/"metal/NativeMetal-fuxi").is_dir())
m = root / "metal/NativeMetal-fuxi"
pm4 = m / "cpp/pm4-a740"
path = Path("objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm")
s = (m / path).read_text()
assert "if (packedCs) opdGalleryBind030(tex,2" in s
assert "opdGalleryBind030(tex, bindlessSlot == 1u ? 1 : 3" in s
assert "opdGalleryEvent030(colorTextures[i],0" in s

def func(text,name):
    i=text.index(name)
    return text[i:text.index("\n}",i)+2]+"\n"

code=r"""
#include "pm4_a740/descriptors_a740.h"
#include "pm4_a740/mesa_a740_regs.hpp"
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstring>
#include <cstdio>
#include <initializer_list>
using NSUInteger=size_t;
#define getprogname() process
#define nil nullptr
const char *process;
static int logs;
static char line[320];
#define os_log(tag,fmt,...) do { ++logs; snprintf(line,sizeof(line),fmt,__VA_ARGS__); } while(0)
struct NMV2Texture {
    std::atomic<unsigned> _cachedA740DescState{2};
    uint64_t _cachedA740DescGpuVa=0x100000000ULL;
    struct { uint64_t gpu_va=0x100000000ULL; } _res;
    uint32_t _cachedA740Descriptor[16]{};
    bool _iosurface=true,_iosurfaceShadowRoot=false,_framebufferOnly=false;
    unsigned _rotation=0,_gpuRotPhysW=1000,_gpuRotPhysH=707;
};
"""
fn="static inline uint8_t nm_v2_resolve_iosurface_rot_mode("
upstream = root/"upstream/NativeMetal"/path
if upstream.is_file():
    code+=func(upstream.read_text(),fn).replace("nm_v2_resolve_iosurface_rot_mode","base_rotation")
else:
    code+="#define base_rotation nm_v2_resolve_iosurface_rot_mode\n"
code+=func(s,fn)
code+=func((m/path).with_name("OpdCompose019.h").read_text(),"static inline bool opdPreview019(")
start=s.index("static inline bool opdGallerySize030(")
code+=s[start:s.index("#endif",start)].replace("__unsafe_unretained ","")
code+=r"""
int main(int argc, char**argv) {
    assert(argc==2);
    process=argv[1];
    static_assert(A6XX_TEX_MEMOBJ_1_WIDTH__SHIFT==0 && A6XX_TEX_MEMOBJ_1_HEIGHT__SHIFT==15);
    static_assert(A6XX_TEX_MEMOBJ_1_WIDTH__MASK==0x7fffu && A6XX_TEX_MEMOBJ_1_HEIGHT__MASK==0x3fff8000u);
    NMV2Texture tex;
    auto pack=[&](unsigned w,unsigned h,unsigned stride) {
        NmA740TextureDescParams params{};
        params.gpu_va=tex._res.gpu_va;
        params.width=w; params.height=h; params.stride_bytes=stride;
        params.depth_or_layers=1; params.mip_levels=1; params.sample_count=1;
        params.pixel_format=NM_FMT_BGRA8_UNORM; params.tex_type=NM_A740_TEX_2D;
        params.layout=NM_LAYOUT_LINEAR;
        assert(nm_a740_pack_texture_descriptor(&params,tex._cachedA740Descriptor)==NM_EMIT_OK);
        assert((tex._cachedA740Descriptor[1]&0x3fffffffu)==(w|(h<<15)));
        assert(!nm_v2_resolve_iosurface_rot_mode(0,w,h,w,h));
        assert(!base_rotation(0,w,h,w,h));
    };
    uint32_t map[4]={8u};
    pack(707,1000,2880);
    assert(!opdPreview019(707,1000) && !opdPreview019(1000,707));
    assert(!opdPreview019(535,378) && !opdPreview019(378,535));
    opdGalleryBind030(&tex,1,3,2120,3000,nil,nullptr,false);
    if(!strcmp(process,"ordinary")) {assert(!logs);return 0;}
    assert(logs==1&&strstr(line,"hw=707x1000 dst=2120x3000 raw=0 path=0 flags=2"));
    opdGalleryBind030(&tex,1,3,2120,3000,nil,map,false);
    assert(logs==2&&strstr(line,"path=1"));
    opdGalleryBind030(&tex,1,3,2120,3000,&tex,nullptr,false);
    assert(logs==3&&strstr(line,"hw=1000x707")&&strstr(line,"path=2"));
    tex._cachedA740DescState=1; opdGalleryBind030(&tex,1,3,2120,3000,nil,map,false);
    tex._cachedA740DescState=2; ++tex._cachedA740DescGpuVa;
    opdGalleryBind030(&tex,1,3,2120,3000,nil,map,false);
    assert(logs==3); --tex._cachedA740DescGpuVa;
    pack(1000,707,4032);
    opdGalleryBind030(&tex,2,128,0,0,nil,map,false);
    assert(logs==4&&strstr(line,"hw=1000x707 dst=0x0 raw=0 path=0"));
    for(int i=0;i<255;++i) opdGalleryBind030(&tex,2,127,0,0,nil,map,false);
    assert(logs==8&&strstr(line,"n=256"));
    for(auto dims : {std::pair{750u,530u},std::pair{535u,378u},std::pair{708u,1000u},
                     std::pair{2120u,3000u},std::pair{3000u,2120u}}) {
        auto [w,h]=dims;
        pack(w,h,(w*4+63)&~63u);
        opdGalleryBind030(&tex,1,3,2120,3000,nil,map,false);
        assert(logs==8);
    }
    opdGalleryBind030(&tex,1,3,707,1000,nil,map,false);
    assert(logs==9&&strstr(line,"hw=3000x2120 dst=707x1000 raw=0 path=1"));
    opdGalleryEvent030(&tex,0,0,0,0,707,1000,false,nullptr,true);
    assert(logs==10&&strstr(line,"stage=0")&&strstr(line,"flags=3"));
}
"""
with tempfile.TemporaryDirectory(prefix="opd-gallery030") as td:
    exe=Path(td)/"gallery030"
    sp.run(["xcrun","--sdk","macosx","clang++","-std=c++20","-O1",
            "-DOPD_RUNTIME_024=1","-DOPD_RUNTIME_027=1","-DOPD_RUNTIME_030=1",
            "-fsanitize=address,undefined","-fno-sanitize-recover=all","-Wl,-dead_strip",
            "-I",m/"schema/include","-I",pm4/"include","-isystem",pm4/"third_party/mesa-registers/generated",
            pm4/"src/descriptors_a740.cpp",pm4/"src/ubwc_a740.cpp","-x","c++","-","-o",exe],
            input=code,text=True,check=True)
    for proc in ("Preferences","PosterBoard","backboardd","SpringBoard","SBRendererService","ordinary"):
        sp.run([exe,proc],check=True)
print("PASS 030 gallery binds, actual descriptor extents, rotation eligibility, AIR masks, stale/disabled cases")
if len(sys.argv)==2:
    bundle=Path(sys.argv[1])/"work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal"
    assert b"nm-opd-gallerybind30:" in bundle.read_bytes()
    print("PASS 030 staged gallery trace")
