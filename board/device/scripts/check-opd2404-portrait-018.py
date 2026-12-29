#!/usr/bin/env python3
"""Replay source/alias selection on a reverse capture, with 017 as the control."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Run with assertions enabled and optionally a build directory")
metal = Path(__file__).resolve().parents[3] / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2"
source = (metal / "NativeAdrenoMetalV2.mm").read_text()


def part(first, stop):
    assert source.count(first) == 1, first
    a = source.index(first)
    return source[a:source.index(stop, a)].replace("__unsafe_unretained ", "").replace(
        "->_desc.", "->_desc->")


fixture = r"""
#include "OpdFrameState.h"
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <mutex>
#include <vector>
#define OPD_RUNTIME_014 1
#define OPD_RUNTIME_015 1
#define NMV2_LOCK_RAW(lock) if (std::lock_guard<std::mutex> guard(lock); true)
#define os_log(...) ((void)0)
using BOOL=bool;
constexpr bool YES=true, NO=false;
constexpr auto nil=nullptr;
enum { NM_LAYOUT_LINEAR, NM_FMT_BGRA8_UNORM, MTLTextureType2D };
enum { MTLTextureUsageShaderRead=1, MTLTextureUsageRenderTarget=4 };
struct Surface { unsigned id=91, seed=2; };
unsigned IOSurfaceGetID(Surface *s) { return s->id; }
unsigned IOSurfaceGetSeed(Surface *s) { return s->seed; }
struct NMV2IoSurfaceRoot {
    Surface *_iosurface;
    OpdRotationState _opdRot;
    std::mutex _cachedGpuRotLock;
};
struct Desc {
    unsigned width=3000, height=2120, usage=5, textureType=MTLTextureType2D;
    unsigned sampleCount=1, arrayLength=1, mipmapLevelCount=1;
};
struct Res { uint64_t gpu_va, size_bytes, token_id; };
struct NMV2Texture {
    Desc *_desc;
    Surface *_iosurface=nullptr;
    NMV2IoSurfaceRoot *_iosurfaceRoot=nullptr;
    NMV2Texture *_parentTexture=nullptr;
    bool _gpuRotLogicalInit=true, _framebufferOnly=true, _borrowedGpuRotRes=true;
    bool _parentBuffer=false, _isBufferShadow=false, _gpuRotDirtyForPhys=true;
    void *_gpuRotPhysSyncedBatch=nullptr;
    unsigned _baseMipLevel=0, _baseArrayLayer=0, _gpuRotPhysW=2120, _gpuRotPhysH=3000;
    unsigned _gpuRotMode=3, _gpuRotPhysBpr=8704, _layout=NM_LAYOUT_LINEAR;
    unsigned _nmPixelFormat=NM_FMT_BGRA8_UNORM, _bufferOffset=0, _bytesPerRow=12032;
    Res _res{0x10000000,2120*12032,1}, _gpuRotPhysView{0x20000000,3000*8704,2};
    struct { uint64_t relOffset=0, byteExtent=3000*8704; } _gpuRotPhysRange{};
};
struct NMV2CommandBuffer {
    struct Write { NMV2Texture *texture; uint64_t epoch; unsigned initialSeed; bool stored; };
    std::vector<Write> _opdRotWrites;
    unsigned _opdReverseReads=0, _opdReverseSkipped=0;
    void *_batch=nullptr;
};
static bool nm_v2_is_cai_backboard(){return true;}
static bool nm_v2_perf_log_enabled(){return false;}
static std::atomic<uint64_t> gNmCaiRejUninit{0};
"""
fixture += part("static inline BOOL nm_v2_u64_ranges_overlap(", "static inline BOOL nm_v2_phys_ranges_overlap(")
fixture += part("static inline void nm_v2_rot_map_log_to_phys(", "#if defined(__aarch64__)")
fixture += part("static inline NMV2Texture *nm_v2_texture_gpu_rot_root(", 'extern "C" bool cai_air_backboard')
fixture += part("static inline BOOL nm_v2_textures_share_iosurface(", "#if OPD_RUNTIME_017")
fixture += "#if OPD_RUNTIME_017\n" + part("// Reverse captures have a landscape", "static inline NMV2Texture *nm_v2_cai_resolve_backdrop_tex(")
fixture += part("struct CaiSampleMap {", "#if OPD_RUNTIME_016") + "};\n"
fixture += r"""
void nm_v2_append_texture_accesses(std::vector<NMV2Texture *> &v,NMV2Texture *t,bool){v.push_back(t);}
void test(unsigned slot, unsigned w,unsigned h,unsigned scenario){
    NMV2CommandBuffer cb,*_cmdBuf=&cb;
    cb._batch=&cb;
    Surface surface;
    NMV2IoSurfaceRoot root{&surface,{},{}};
    Desc in, out{w,h};
    NMV2Texture src{&in,&surface,&root}, target{&out};
    target._res={0x30000000,uint64_t(w)*h*4,3};
    target._framebufferOnly=false;
    target._gpuRotMode=0;
    target._gpuRotPhysW=0;
    NMV2Texture ghost=target;
    ghost._res.gpu_va=0x40000000;
    cb._opdRotWrites.push_back({&src,root._opdRot.begin(),surface.seed,true});
    struct Decl { unsigned count=0; } _declaredResources;
    struct Pipeline { bool _usesArgbufSlots=false, _hasBindingReflection=true; } pipe,*_pipeline=&pipe;
    NMV2Texture *_boundTextures[128]{}, *colors[8]{}, *resolves[8]{};
    uint64_t masks[2]{};
    auto bind=[&](unsigned i,NMV2Texture *t) { _boundTextures[i]=t; masks[i>>6]|=1ULL<<(i&63); };
    bind(slot,&src); bind(127-slot,&target);
    colors[slot&7]=&target;
    switch(scenario){
      case 1:src._gpuRotDirtyForPhys=false;src._gpuRotPhysSyncedBatch=cb._batch;break;
      case 2:target._res.gpu_va=src._res.gpu_va+64;break;
      case 3:target._res.gpu_va=src._gpuRotPhysView.gpu_va;break;
      case 4:src._gpuRotPhysView.gpu_va=src._res.gpu_va;break;
      case 5:--src._gpuRotPhysView.size_bytes;break;
      case 6:target._framebufferOnly=true;break;
      case 7:target._baseMipLevel=1;break;
      case 8:target._parentBuffer=true;break;
      case 9:target._gpuRotMode=3;break;
      case 10:in.usage=7;break;
      case 11:bind(slot^64u,&ghost);colors[(slot+1)&7]=&ghost;break;
      case 12:resolves[0]=&ghost;pipe._hasBindingReflection=false;break;
      case 13:target._iosurface=&surface;break;
      case 14:++surface.seed;break;
      case 15:cb._opdRotWrites.back().stored=false;break;
      case 16:root._opdRot.begin();break;
      case 17:src._framebufferOnly=false;break;
      case 18:src._gpuRotMode=1;break;
      case 19:src._gpuRotPhysRange.relOffset=64;break;
    }
    auto *physical=nm_v2_texture_sample_gpu_rot_root(&src,NO);
    assert((physical!=nullptr)==(scenario!=17));
    assert(!nm_v2_texture_sample_gpu_rot_root(&src,YES));
    assert(!CaiSampleMap::eligible(slot,false,&src,physical));
    bool logical=scenario>=2 && scenario<=12;
    if(scenario==19)logical=true;
    if(scenario<=1)logical=!(w==530 && h==750) && !(w==2120 && h==3000) &&
                           (!OPD_RUNTIME_018 || w>=3000 || h>=2120);
    assert(opdReverseRead(&cb,&src,physical,colors,resolves)==logical);
    if(scenario<=1){
        NMV2Texture view=src;
        view._parentTexture=&src; view._gpuRotMode=0;
        auto *owner=nm_v2_texture_sample_gpu_rot_root(&view,NO);
        assert(owner==&src && !opdReverseRead(&cb,&view,owner,colors,resolves));
    }
    const auto _csTexMaskLo=masks[0], _csTexMaskHi=masks[1];
    uint64_t opdPendingLogical[2]{};
    const bool caiCsAccSkip=true;
    auto computeTexWritable=[&](NMV2Texture *,unsigned t){return t!=slot;};
    std::vector<NMV2Texture *> _scratchPhysAcc;
#if OPD_RUNTIME_015
"""
fixture += part("auto opdPrepareLogical = ", "        const uint32_t openClShiftAcc")
fixture += r"""
    assert(bool((opdPendingLogical[slot>>6]>>(slot&63))&1)==logical);
    assert(std::count(_scratchPhysAcc.begin(),_scratchPhysAcc.end(),&src)==!logical);
}
int main(){
    assert(!nm_v2_u64_ranges_overlap(0x1000,64,0x1040,64));
    assert(nm_v2_u64_ranges_overlap(0x1040,64,0x1000,65));
    for(unsigned slot=0;slot<128;++slot){
        for(unsigned s=0;s<20;++s)test(slot,598,424,s);
        for(unsigned s:{0u,1u}){
            test(slot,1,1,s);test(slot,2,3,s);test(slot,530,750,s);
            test(slot,3000,2120,s);test(slot,2120,3000,s);
        }
    }
    // Read the existing rotation mapping over the complete reverse capture.
    for(size_t x=0;x<3000;++x)for(size_t y=0;y<2120;++y){
        size_t px,py;
        nm_v2_rot_map_log_to_phys(x,y,2120,3000,3,&px,&py);
        assert(px==y && py==2999-x && py*8704+px*4+4<=3000*8704);
    }
    puts(OPD_RUNTIME_018 ? "PASS 018 reduced captures, both stages, 128 slots and alias guards"
                         : "PASS 017 control reproduces 598x424 owner/view mismatch");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "portrait"
    for version in [0, 1]:
        subprocess.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++17", "-O1",
                        "-Wall", "-Wextra", "-Werror", "-DOPD_RUNTIME_017=1",
                        "-DOPD_RUNTIME_016=1", f"-DOPD_RUNTIME_018={version}",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-I", metal, "-x", "c++", "-", "-o", exe],
                       input=fixture, text=True, check=True)
        subprocess.run([exe], check=True)

if len(sys.argv) == 2:
    linked = Path(sys.argv[1]) / "work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal"
    image = linked.read_bytes()
    if b"-ca-uv513-opd020" in image:
        assert b"nm-opd-sample20: cs=" in image
    else:
        assert b"nm-opd-capture: cs=" in image and b"nm-opd-portrait: cs=" in image
    print("PASS 018 staged Metal capture selection markers")
