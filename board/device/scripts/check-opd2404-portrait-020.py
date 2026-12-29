#!/usr/bin/env python3
"""Replay the Metal and AIR panel read contract without a device or a GPU."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Run with assertions enabled and optionally a build directory")
root = Path(__file__).resolve().parents[3]
native = root / "metal/NativeMetal-fuxi"
objc = native / "objc/NativeAdrenoMetalV2"
air = native / "cpp/air-to-nir"
mm = (objc / "NativeAdrenoMetalV2.mm").read_text()
nir = (air / "src/air_to_nir.cpp").read_text()


def fragment(start, end):
    assert mm.count(start) == 1, start
    pos = mm.index(start)
    return (mm[pos:mm.index(end, pos)].replace("__unsafe_unretained ", "")
            .replace("->_desc.", "->_desc->")
            .replace(" in cb->_pendingGpuRotPresentTextures", " : cb->_pendingGpuRotPresentTextures"))


def method(start):
    pos = nir.index(start)
    return nir[pos:nir.index("\n    }", pos) + 6] + "\n"


# Probe real binding decisions, substituting only API boundaries.
fixture = r"""
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <mutex>
#include <vector>
#include "OpdFrameState.h"
#include "air_to_nir/opd_panel_map.h"
#define NMV2_LOCK_RAW(lock) if (std::lock_guard<std::mutex> guard(lock); true)
#define os_log(...) ((void)0)
using BOOL=bool;
constexpr bool YES=true, NO=false;
constexpr auto nil=nullptr;
enum { NM_LAYOUT_LINEAR, NM_FMT_BGRA8_UNORM, NM_FMT_BGRA8_UNORM_SRGB,
       NM_FMT_RGBA16_FLOAT, MTLTextureType2D };
struct Surface { unsigned id=100,seed=2; };
unsigned IOSurfaceGetID(Surface *s) { return s->id; }
unsigned IOSurfaceGetSeed(Surface *s) { return s->seed; }
struct NMV2IoSurfaceRoot {
    Surface *_iosurface;
    OpdRotationState _opdRot{};
    std::mutex _cachedGpuRotLock{};
};
struct Desc {
    unsigned width=2120,height=3000,textureType=MTLTextureType2D;
    unsigned sampleCount=1,arrayLength=1,mipmapLevelCount=1;
};
struct NMV2Texture {
    Desc *_desc;
    Surface *_iosurface;
    NMV2IoSurfaceRoot *_iosurfaceRoot;
    NMV2Texture *_parentTexture=nullptr;
    bool _gpuRotLogicalInit=true,_framebufferOnly=true,_borrowedGpuRotRes=true;
    bool _gpuRotDirtyForPhys=true,_iosurfaceShadowRoot=false;
    unsigned _gpuRotPhysW=3000,_gpuRotPhysH=2120,_gpuRotPhysBpr=12032,_gpuRotMode=3;
    unsigned _baseMipLevel=0,_baseArrayLayer=0,_iosurfacePlane=0,_bufferOffset=0;
    unsigned _layout=NM_LAYOUT_LINEAR,_bytesPerRow=8704,_nmPixelFormat=NM_FMT_BGRA8_UNORM;
    struct Res { uint64_t gpu_va,size_bytes; };
    Res _res{1,8704*3000},_gpuRotPhysView{2,12032*2120};
    struct { uint64_t relOffset=0,byteExtent=12032*2120; } _gpuRotPhysRange{};
};
struct NMV2CommandBuffer {
    struct Write { NMV2Texture *texture; uint64_t epoch; unsigned initialSeed; bool stored; };
    std::vector<Write> _opdRotWrites;
    std::vector<NMV2Texture *> _pendingGpuRotPresentTextures;
    NMV2Texture *_caiLogicalRotTex=nullptr;
    void *_batch=this;
};
static bool backboard=true;
static bool nm_v2_is_cai_backboard(){return backboard;}
static std::atomic<uint64_t> gNmCaiRejUninit{0};
"""
fixture += fragment("static inline BOOL nm_v2_textures_share_iosurface(", "#if OPD_RUNTIME_017")
fixture += fragment("static bool opdReverseRead(", "\n#endif\n\nstatic inline NMV2Texture *nm_v2_cai_resolve_backdrop_tex")
fixture += fragment("static bool opdFeedback020(", "static void opdSampleLog020(")
fixture += fragment("struct CaiSampleMap {", "// Unknown initially means Store")
fixture += "#endif\n"
fixture += fragment("static inline void nm_v2_rot_map_log_to_phys(", "\n}") + "\n}\n"
fixture += r"""
static void testCsFeedback(unsigned slot) {
    Surface panel,alias=panel;
    NMV2IoSurfaceRoot root{&panel};
    Desc portrait;
    NMV2Texture source{&portrait,&panel,&root}, other{&portrait,&alias,&root};
    NMV2Texture view=other;
    view._parentTexture=&other;
    view._iosurface=nullptr;
    NMV2Texture *_boundTextures[128]{};
    const unsigned out=127-slot;
    _boundTextures[slot]=&source;
    _boundTextures[out]=&view;
    const uint64_t _csTexMaskLo=1ULL<<((slot<64?slot:out)&63u);
    const uint64_t _csTexMaskHi=1ULL<<((slot>=64?slot:out)&63u);
    uint64_t opdCsFeedback[2]{};
    bool writable=false;
    auto computeTexWritable=[&](NMV2Texture *,unsigned index){return index==out && writable;};
"""
fixture += fragment("auto opdComputeFeedback = ", "#endif")
fixture += r"""
    assert(!opdComputeFeedback(&source,slot));
    writable=true;
    ++alias.id;
    assert(!opdComputeFeedback(&source,slot));
    --alias.id;
    assert(opdComputeFeedback(&source,slot));
    assert(opdCsFeedback[slot>>6]==(1ULL<<(slot&63u)) && !opdCsFeedback[out>>6]);
}

struct nir_def { float x,y; unsigned num_components=2,bit_size=32; };
struct Test {
    int b_;
    nir_def parts[2],sub,result;
    nir_def *nir_channel(int*,nir_def *v,int i){parts[i]={i?v->y:v->x,0,1};return parts+i;}
    nir_def *nir_fsub(int*,nir_def *a,nir_def *b){sub={a->x-b->x,0,1};return &sub;}
    nir_def *nir_isub(int*,nir_def *a,nir_def *b){sub={float(int(a->x)-int(b->x)),0,1};return &sub;}
    nir_def *nir_vec2(int*,nir_def *x,nir_def *y){result={x->x,y->x};return &result;}
    nir_def *nir_bcsel(int*,nir_def *use,nir_def *a,nir_def *b){return use->x?a:b;}
"""
fixture += method("nir_def *caiTurnPair(")
fixture += r"""
    nir_def run(float x,float y,bool fp,float edge,bool use=true){
        nir_def flag{float(use),0,1},xy{x,y},extent{edge,0,1};
        return *caiTurnPair(&flag,&xy,fp,&extent);
    }
};

static void testRead() {
    Surface panel,alias=panel;
    NMV2IoSurfaceRoot root{&panel};
    Desc portrait,landscape{3000,2120};
    NMV2Texture src{&portrait,&panel,&root};
    NMV2Texture direct{&landscape,&alias,&root};
    direct._gpuRotMode=0; direct._bytesPerRow=12032;
    NMV2Texture view=direct;
    view._parentTexture=&direct; view._iosurface=nullptr;
    NMV2Texture *colors[8]{}, *resolves[8]{};
    NMV2CommandBuffer cb;
    cb._opdRotWrites.push_back({&src,root._opdRot.begin(),panel.seed,true});
    assert(!opdFeedback020(&src,colors,resolves));
    for (unsigned i=0;i<8;i++) {
        colors[i]=&view; assert(opdFeedback020(&src,colors,resolves)); colors[i]=nullptr;
        resolves[i]=&view; assert(opdFeedback020(&src,colors,resolves)); resolves[i]=nullptr;
    }
    assert(opdFlushRoot020(&cb,&view,nullptr)==&src);
    ++alias.id; assert(!opdFlushRoot020(&cb,&view,nullptr)); --alias.id;
    ++panel.seed; assert(!opdFlushRoot020(&cb,&view,nullptr)); --panel.seed;
    ++direct._bytesPerRow; assert(!opdFlushRoot020(&cb,&view,nullptr)); --direct._bytesPerRow;
    cb._opdRotWrites.back().stored=false;
    assert(!opdFlushRoot020(&cb,&view,nullptr));
    cb._opdRotWrites.back().stored=true;
    backboard=false; assert(!opdFlushRoot020(&cb,&view,nullptr)); backboard=true;
    NMV2Texture sibling=src;
    sibling._gpuRotDirtyForPhys=false;
    CaiSampleMap same{},stale{};
    assert(same.texture(20,false,&sibling,&sibling,&cb));
    sibling._res.gpu_va=3;
    bool late=false;
    assert(!stale.texture(20,false,&sibling,&sibling,&cb,&late) && late && !stale.any());
    assert(!sibling._gpuRotLogicalInit && opdFlushRoot020(&cb,&sibling,&sibling)==&src);
    NMV2Texture reverse=src;
    reverse._desc=&landscape;
    reverse._gpuRotPhysW=2120; reverse._gpuRotPhysH=3000;
    reverse._gpuRotPhysBpr=8704; reverse._bytesPerRow=12032;
    for (unsigned t=0;t<128;++t) {
        testCsFeedback(t);
        CaiSampleMap map{};
        assert(map.texture(t,false,&src,&src,&cb));
        for(unsigned i=0;i<128;++i)
            assert(bool(map.read[i/32] & (1u<<(i%32)))==(t==i));
        assert(!map.texture(t,true,&src,&src,&cb));
        assert(!map.texture(t,false,&reverse,&reverse,&cb));
        assert(!opdReverseRead(&cb,&reverse,&reverse,colors,resolves));
        assert(!opdReverseRead(&cb,&reverse,&reverse,nullptr,nullptr,true));
        assert(!opdReverseRead(&cb,&reverse,&reverse,nullptr,nullptr));
    }
    for(unsigned slot=0;slot<256;++slot){
        CaiSampleMap map{};
        uint32_t desc[]={0,0x20};
        map.sampler(slot,desc);
        for(unsigned i=0;i<256;++i)
            assert(bool(map.pixel[i/32] & (1u<<(i%32)))==(i==slot && i<232));
    }
    for(unsigned i=0;i<11;++i){
        auto x=src;
        auto d=portrait;
        x._desc=&d;
        switch(i){
            case 0: x._gpuRotMode=1; break;
            case 1: x._gpuRotLogicalInit=false; break;
            case 2: x._gpuRotPhysW=2120; break;
            case 3: x._gpuRotPhysH=3000; break;
            case 4: x._iosurfacePlane=1; break;
            case 5: x._baseMipLevel=1; break;
            case 6: x._baseArrayLayer=1; break;
            case 7: x._framebufferOnly=false; break;
            case 8: d.mipmapLevelCount=2; break;
            case 9: d.sampleCount=4; break;
            case 10: d.arrayLength=2; break;
        }
        assert(!CaiSampleMap::eligible(0,false,&x,&x));
    }
    assert(!CaiSampleMap::eligible(128,false,&src,&src));
    puts("PASS 020 128 textures, 232 samplers, parent aliases, feedback, epoch, reverse and stale logical reads");
}

int main(){
    testRead();
    Test test{};
    constexpr int W=nm::opd_panel::logicalWidth,H=nm::opd_panel::logicalHeight;
    for (int y=0;y<H;++y) for(int x=0;x<W;++x){
        size_t col,row;
        nm_v2_rot_map_log_to_phys(x,y,H,W,3,&col,&row);
        auto xy=test.run(col,row,false,W-1);
        auto fp=test.run(col+.5f,row+.5f,true,W);
        auto uv=test.run((col+.5f)/H,(row+.5f)/W,true,1);
        assert(xy.x==x && xy.y==y && fp.x==x+.5f && fp.y==y+.5f);
        assert(fabsf(uv.x*W-fp.x)<.001f && fabsf(uv.y*H-fp.y)<.001f);
        auto direct=test.run(col,row,false,W-1,false);
        assert(direct.x==col && direct.y==row);
    }
    for(int x=-8;x<=8;++x)for(int y=-8;y<=8;++y){
        auto d=test.run(x,y,false,0);
        auto g=test.run(x/16.f,y/16.f,true,0);
        assert(d.x==-y && d.y==x && g.x==-y/16.f && g.y==x/16.f);
    }
    puts("PASS 020 6360000 physical texels, centers, UVs, passthrough, offsets and gradients");
}
"""

for marker in ("!feedbackCs &&", "!feedbackFs &&", "if (!crop) return tex;",
               "vaTable.panel = caiFs", "vaTable.panel = caiCs",
               "memcpy(poolBase + offset, &caiFs, sizeof(caiFs))"):
    assert marker in mm, marker
for marker in ("opd_panel::vaOffset + ld.base_off", "nir_intrinsic_set_range_base(ld.intr, new_off)",
               "opd_panel::vaBytes", "cs ? opd_panel::vaOffset : 0u", "1u - comp",
               "opd_panel::logicalWidth - 1", "smp_ptr.desc_slot < opd_panel::samplers",
               "caiTurnPair(turn, ddx_val", "caiTurnPair(turn, ddy_val", "!is_compare && !is_gather"):
    assert marker in nir, marker
assert mm.count("physRotRoot = bindRoot020;") == 2
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "portrait"
    compiler = ["xcrun", "--sdk", "macosx", "clang++", "-std=c++20", "-O1",
                "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
                "-DOPD_RUNTIME_014=1", "-DOPD_RUNTIME_016=1", "-DOPD_RUNTIME_020=1",
                "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                "-I", objc, "-I", air / "include"]
    subprocess.run(compiler + ["-x", "c++", "-", "-o", exe], input=fixture, text=True, check=True)
    subprocess.run([exe], check=True)

if len(sys.argv) == 2:
    staged = Path(sys.argv[1]) / "work/metal/out"
    image = (staged / "NativeAdrenoMetal.bundle/NativeAdrenoMetal").read_bytes()
    archive = (staged / "libair_to_nir.a").read_bytes()
    assert b"nm-opd-sample20: cs=" in image
    for blob in (archive, image):
        assert b"-ca-uv513-opd020" in blob
    print("PASS 020 staged panel binding and AIR compiler revision")

