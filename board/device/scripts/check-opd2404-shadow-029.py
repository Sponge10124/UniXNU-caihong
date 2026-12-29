#!/usr/bin/env python3
"""Replay the two CA framebuffer read paths at 2144 vs 2176 bytes/row."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("usage: check-opd2404-shadow-029.py [build-dir]")
native = Path(__file__).resolve().parents[3] / "metal/NativeMetal-fuxi"
mm = (native / "objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm").read_text()
air = native / "cpp/air-to-nir"
nir = (air / "src/air_to_nir.cpp").read_text()


def part(begin, end, source=mm):
    pos = source.index(begin)
    return source[pos:source.index(end, pos)].replace("__unsafe_unretained ", "").replace(
        "->_desc.", "->_desc->")


def function(begin):
    return part(begin, "\n}") + "\n}\n"


code = r'''
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
#include "air_to_nir/opd_panel_map.h"
using namespace nm;
using NSUInteger=size_t;
using BOOL=bool;
constexpr bool NO=false,YES=true;
constexpr auto nil=nullptr;
constexpr unsigned MTLTextureType2D=2, MTLTextureUsageRenderTarget=4, MTLTextureUsageShaderRead=1,
    NM_FMT_BGRA8_UNORM=80, NM_LAYOUT_LINEAR=0;
struct Desc {
    unsigned width=750,height=530,usage=5,textureType=2,mipmapLevelCount=1,sampleCount=1,arrayLength=1;
};
struct View { uint64_t gpu_va=4096, size_bytes=3008*530, token_id=1; };
struct NMV2IoSurfaceShadowRoot {
    unsigned _rotMode=3,_rotBpp=4,_plane=0,_slice=0,_shadowWidth=750,_shadowHeight=530,
        _physWidth=530,_planeHeight=750,_origBpr=2144,_shadowBpr=3008,_boGeneration=1;
    void *_iosurface=this;
    View _res{};
    struct {uint64_t relOffset=0, byteExtent=2144*749+2120;} _physRange{};
};
struct NMV2Texture {
    Desc *_desc;
    NMV2IoSurfaceShadowRoot *_iosurfaceShadowRoot;
    void *_iosurface;
    unsigned _framebufferOnly=1,_rotation=3,_gpuRotMode=0,_iosurfacePlane=0,
        _baseMipLevel=0,_baseArrayLayer=0,_bufferOffset=0,_nmPixelFormat=NM_FMT_BGRA8_UNORM,
        _layout=NM_LAYOUT_LINEAR,_bytesPerRow=3008,_gpuRotPhysW=0,_gpuRotPhysH=0,_gpuRotPhysBpr=0,
        _isCaiDisplayFramebuffer=0;
    NMV2Texture *_parentTexture=nullptr;
    void *_parentBuffer=nullptr;
    View _res{},_gpuRotPhysView{};
};
static bool ca=true;
static bool nm_v2_is_cai_backboard(){return ca;}
static unsigned nlogs;
static char last[512];
#define os_log(target,...) (++nlogs, snprintf(last,sizeof(last),__VA_ARGS__))
static_assert(opd_panel::quarterBit == 233 && opd_panel::wideWord == 11 && opd_panel::mapBytes==48);
'''
code += function("static inline BOOL nm_v2_plane_needs_shadow(")
code += part("static inline uint8_t nm_v2_resolve_iosurface_rot_mode(", "#if OPD_RUNTIME_020")
code += part("enum class OpdShadowStep029", "\n#endif")
code += function("static inline NMV2Texture *nm_v2_texture_gpu_rot_root(")
code += function("static inline NMV2Texture *nm_v2_texture_sample_gpu_rot_root(")
code += part("struct CaiSampleMap {", "    static bool eligible(")
code += part("    void sampler(unsigned slot, const uint32_t *desc)", "static_assert(sizeof(CaiSampleMap)")
code += function("static OpdShadowRead029 opdShadowBind029(")
code += r'''
// Execute the same AIR coordinate/edge selection with scalar values.
enum class AirStage { Fragment, Compute };
struct PointerRef { unsigned metal_index; };
struct nir_def { float x=0,y=0; unsigned num_components=2,bit_size=32; };
struct IR {
    struct {AirStage stage=AirStage::Fragment;} entry_;
    int b_=0;
    CaiSampleMap map;
    nir_def channels[2],delta,pair,bits,edges[3];
    nir_def *nir_imm_float(int*,float x){auto &e=edges[x>2500?2:x>1000?1:0]; e={x,0,1}; return &e;}
    nir_def *nir_imm_int(int *b,int x){return nir_imm_float(b,float(x));}
    nir_def *nir_bcsel(int*,nir_def *c,nir_def *x,nir_def *y){return c->x?x:y;}
    nir_def *nir_channel(int*,nir_def *p,int i){channels[i]={i?p->y:p->x,0,1};return &channels[i];}
    nir_def *nir_fsub(int*,nir_def *x,nir_def *y){delta={x->x-y->x,0,1};return &delta;}
    nir_def *nir_isub(int*,nir_def *x,nir_def *y){delta={float(int(x->x)-int(y->x)),0,1};return &delta;}
    nir_def *nir_vec2(int*,nir_def *x,nir_def *y){pair={x->x,y->x};return &pair;}
    nir_def *caiBit(unsigned word,unsigned bit){
        assert(word==11);
        bits={float((map.pixel[word-4]>>(bit&31))&1u),0,1}; return &bits;
    }
'''
for method in ("nir_def *caiTurnPair(", "nir_def *caiEdge027("):
    code += part(method, "\n    }", nir) + "\n    }\n"
code += r'''
};
using Read=OpdShadowRead029;
int main(){
    assert(nm_v2_resolve_iosurface_rot_mode(3,750,530,530,750)==3);
    size_t w=530,h=750;
    assert(!opdActivePlane027(3,750,530,w,h));
    assert(nm_v2_plane_needs_shadow(2144,0) && !nm_v2_plane_needs_shadow(2176,0));
    Desc desc;
    NMV2IoSurfaceShadowRoot r;
    NMV2Texture src{&desc,&r,r._iosurface}, aligned=src;
    aligned._gpuRotMode=3; aligned._iosurfaceShadowRoot=nil;
    aligned._gpuRotPhysW=530; aligned._gpuRotPhysH=750; aligned._gpuRotPhysBpr=2176;
    assert(nm_v2_texture_sample_gpu_rot_root(&aligned,NO)==&aligned);
    assert(nm_v2_texture_sample_gpu_rot_root(&aligned,YES)==nil);
    assert(nm_v2_texture_sample_gpu_rot_root(&src,NO)==nil);
    // Two asymmetric images through the same shadow, including both
    // scalar tails per tile and a short final physical row.
    constexpr unsigned W=750,H=530,LP=752,PP=536,AP=544;
    std::vector<uint32_t> image(LP*H), loaded(LP*H);
    std::vector<uint32_t> phys(PP*(W-1)+H,~0u), direct(AP*W,~0u);
    for (unsigned frame : {0u,1u}) {
        for (unsigned y=0;y<H;++y) for (unsigned x=0;x<W;++x) {
            auto value=frame*1000000u+y*W+x+1;
            image[y*LP+x]=value;
            direct[(W-1-x)*AP+y]=value;
        }
        nm_v2_rotate_writeback_plane((uint8_t*)phys.data(),PP*4,H,W,
            (const uint8_t*)image.data(),LP*4,W,H,4,3);
        nm_v2_rotate_upload_plane((uint8_t*)loaded.data(),LP*4,W,H,
            (const uint8_t*)phys.data(),PP*4,H,W,4,3);
        assert(loaded==image);
        for(unsigned y=0;y<W-1;++y) for(unsigned x=H;x<PP;++x)
            assert(phys[y*PP+x]==~0u);
        for (auto stage : {AirStage::Fragment,AirStage::Compute}) {
            IR ir{}; ir.entry_.stage=stage;
            auto &map=ir.map;
            uint32_t sampler[]={0,32};
            map.sampler(231,sampler);
            assert(opdShadowBind029(map,&src,3,true,false,false)==Read::Mapped);
            assert(map.read[0]==8 && map.pixel[7]==(128|512));
            assert(ir.caiEdge027({4},false)->x==2119);
            nir_def edge=*ir.caiEdge027({3},false),fp=*ir.caiEdge027({3},true);
            assert(edge.x==749 && fp.x==750);
            nir_def yes{1},unit{1};
            unsigned mismatch028=0;
            for (unsigned y=0;y<W;++y) for (unsigned x=0;x<H;++x) {
                assert(phys[y*PP+x]==direct[y*AP+x]);
                nir_def p{float(x),float(y)};
                const auto q=*ir.caiTurnPair(&yes,&p,false,&edge);
                assert(q.x==749-y && q.y==x && loaded[unsigned(q.y)*LP+unsigned(q.x)]==direct[y*AP+x]);
                p={x+.5f,y+.5f};
                const auto center=*ir.caiTurnPair(&yes,&p,true,&fp);
                assert(center.x==q.x+.5f && center.y==q.y+.5f);
                p={p.x/H,p.y/W};
                const auto uv=*ir.caiTurnPair(&yes,&p,true,&unit);
                assert(unsigned(uv.x*W)==q.x && unsigned(uv.y*H)==q.y);
                mismatch028+=loaded[unsigned(p.y*H)*LP+unsigned(p.x*W)]!=direct[y*AP+x];
            }
            assert(mismatch028>390000);
            printf("PASS 029 %s image %u, physical vs shadow mismatches in 028 model %u, now 0/397500\n",
                stage==AirStage::Fragment?"FS":"CS",frame,mismatch028);
            map={};
            assert(ir.caiEdge027({3},false)->x==2119);
            map.pixel[7]=256;
            assert(ir.caiEdge027({3},false)->x==(stage==AirStage::Fragment?2999:2119));
        }
    }
    auto reject=[&](Read expected,unsigned slot=3,bool reflected=true,bool write=false,bool feedback=false){
        CaiSampleMap map{};
        assert(opdShadowBind029(map,&src,slot,reflected,write,feedback)==expected);
        assert(!map.any()&&map.pixel[7]==0);
    };
    reject(Read::Slot,2); reject(Read::Binding,3,false); reject(Read::Binding,3,true,true);
    reject(Read::Feedback,3,true,false,true);
    ca=false; reject(Read::Binding); ca=true;
    src._framebufferOnly=0; reject(Read::Source); src._framebufferOnly=1;
    src._rotation=0; reject(Read::Source); src._rotation=3;
    desc.usage=1; reject(Read::Source); desc.usage=5;
    desc.width=535; reject(Read::Source); desc.width=W;
    src._res.gpu_va+=64; reject(Read::Source); src._res.gpu_va-=64;
    r._rotMode=1; reject(Read::Geometry); r._rotMode=3;
    r._origBpr=2176; reject(Read::Geometry); r._origBpr=2144;
    --r._physRange.byteExtent; reject(Read::Geometry); ++r._physRange.byteExtent;
    unsigned before=nlogs;
    for (unsigned i=0;i<1024;++i) opdShadowTrace029(&r,OpdShadowStep029::Fragment,3,1,1,Read::Mapped);
    assert(nlogs==before+3 && strstr(last,"path=1"));
    puts("PASS 029 shadow source, feedback, range, slot, ABI, log cap");
}
'''
# The map affects only sampling. The GPU must still retain and synchronize
# the logical BO. Keep both normal access collectors enabled.
assert mm.count("opdShadowBind029(") == 3
assert mm.index("(void)opdComputeFeedback(tex, t)") < mm.index("opdShadowBind029(caiCs")
assert "nm_v2_append_texture_accesses(_slots->scratchPhysAcc, tex, texWritable)" in mm
assert "nm_v2_append_texture_accesses(_scratchPhysAcc, tex, tw)" in mm
assert "caiEdge027(rtex_ptr, false)" in nir and nir.count("caiEdge027(stex_ptr, true)") == 2
with tempfile.TemporaryDirectory(prefix="opd-shadow029-") as td:
    exe = Path(td) / "shadow"
    subprocess.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++20", "-O1",
                    "-Wall", "-Wextra", "-Werror", "-DOPD_RUNTIME_023=1", "-DOPD_RUNTIME_024=1",
                    "-DOPD_RUNTIME_027=1", "-DOPD_RUNTIME_029=1", "-fsanitize=address,undefined",
                    "-fno-sanitize-recover=all", "-I", air / "include", "-x", "c++", "-", "-o", exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)

if len(sys.argv) == 2:
    staged = Path(sys.argv[1]) / "work/metal/out"
    bundle = (staged / "NativeAdrenoMetal.bundle/NativeAdrenoMetal").read_bytes()
    for image in (bundle, (staged / "libair_to_nir.a").read_bytes()):
        assert b"-ca-uv513-opd020-display027-shadow029" in image
    assert b"nm-opd-shadow29:" in bundle
    print("PASS 029 staged AIR cache key and shadow trace")
