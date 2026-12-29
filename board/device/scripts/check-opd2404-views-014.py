#!/usr/bin/env python3
"""Exercise the actual 014 Metal view resolver with in-memory IOSurface fixtures."""
from pathlib import Path
import subprocess as sp
import tempfile

metal = Path(__file__).resolve().parents[3] / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2"
source = (metal / "NativeAdrenoMetalV2.mm").read_text()


def fragment(first, after):
    if source.count(first) != 1:
        raise RuntimeError("Missing or ambiguous Metal test anchor " + first)
    start = source.index(first)
    # Objective-C property reads on the descriptor become plain C++ member reads.
    body = source[start:source.index(after, start)].replace("__unsafe_unretained ", "")
    return body.replace("->_desc.", "->_desc->")


code = r"""
#include "OpdFrameState.h"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#define OPD_RUNTIME_014 1
#define NMV2_LOCK_RAW(lock) if (std::lock_guard<std::mutex> guard(lock); true)
using BOOL = bool;
constexpr bool YES=true, NO=false;
constexpr auto nil = nullptr;
enum { NM_LAYOUT_LINEAR=0, NM_FMT_RGBA16_FLOAT=1, NM_FMT_BGRA8_UNORM=2,
       NM_FMT_BGRA8_UNORM_SRGB=3, MTLTextureType2D=4 };
enum { MTLTextureUsageShaderRead=1, MTLTextureUsageShaderWrite=2 };
struct Surface { uint32_t id, seed; };
uint32_t IOSurfaceGetID(Surface *p) { return p->id; }
uint32_t IOSurfaceGetSeed(Surface *p) { return p->seed; }
struct NMV2IoSurfaceRoot {
    Surface *_iosurface = nullptr;
    OpdRotationState _opdRot;
    std::mutex _cachedGpuRotLock;
};
struct Desc {
    unsigned width, height, usage=MTLTextureUsageShaderRead;
    unsigned textureType=MTLTextureType2D, sampleCount=1, mipmapLevelCount=1, arrayLength=1;
};
struct NMV2Texture {
    Desc *_desc;
    Surface *_iosurface;
    NMV2IoSurfaceRoot *_iosurfaceRoot;
    NMV2Texture *_parentTexture=nullptr;
    bool _borrowedGpuRotRes=false, _gpuRotLogicalInit=false;
    bool _iosurfaceShadowRoot=false, _isBufferShadow=false, _parentBuffer=false;
    unsigned _baseMipLevel=0, _baseArrayLayer=0, _bufferOffset=0;
    unsigned _layout=NM_LAYOUT_LINEAR, _nmPixelFormat=NM_FMT_BGRA8_UNORM;
    unsigned _gpuRotMode=0, _gpuRotPhysBpr=12032, _bytesPerRow=12032;
    unsigned char _swizzle[4]={0,1,2,3};
    struct { uint64_t relOffset=0, byteExtent=12032u*2120; } _physRange{};
    struct { uint64_t token_id=0; } _gpuRotPhysView{};
};
struct NMV2CommandBuffer {
    struct Write { NMV2Texture *texture; uint64_t epoch; uint32_t initialSeed; bool stored; };
    std::vector<Write> _opdRotWrites;
    NMV2Texture *_caiLogicalRotTex=nullptr;
    unsigned _opdViewReject=0, _opdViewAlias=0, _opdViewCrop=0;
};
static std::atomic<uint64_t> gNmCaiRedirHits{0};
static bool backboard=true;
static bool nm_v2_is_cai_backboard() { return backboard; }
"""
code += fragment("static inline NMV2Texture *nm_v2_texture_gpu_rot_root(",
                 "static inline NMV2Texture *nm_v2_texture_sample_gpu_rot_root(")
code += fragment("static inline BOOL nm_v2_textures_share_iosurface(", "struct CaiSampleMap {")
code += r"""
int main() {
    Surface panel{30,7}, alias{30,7}, unrelated{31,7};
    NMV2IoSurfaceRoot root;
    root._iosurface = &panel;
    Desc landscape{3000,2120}, portrait{2120,3000};
    NMV2Texture physical{&landscape,&alias,&root}, logical{&portrait,&panel,&root};
    logical._gpuRotMode=3;
    logical._gpuRotPhysView.token_id=1;
    logical._gpuRotLogicalInit=logical._borrowedGpuRotRes=true;
    NMV2CommandBuffer cb;
    cb._caiLogicalRotTex=&logical;
    auto resolve=[&](NMV2Texture &t, bool crop=false, bool conflict=false) {
        return nm_v2_cai_resolve_backdrop_tex(&cb,&t,conflict,crop);
    };
    assert(resolve(physical)==&physical);
    cb._opdRotWrites.push_back({&logical,root._opdRot.begin(),panel.seed,true});
    assert(resolve(physical)==&logical && cb._opdViewAlias==1);
    NMV2Texture view=physical;
    view._iosurfaceRoot=nullptr;
    assert(resolve(view)==&view);
    view._parentTexture=&physical;
    assert(resolve(view)==&logical && !view._iosurfaceRoot);
    assert(resolve(view,true)==&logical && cb._opdViewCrop==1);
    assert(resolve(view,false,true)==&view);
    backboard=false;
    assert(resolve(view)==&view);
    backboard=true;
    view._iosurface=&unrelated;
    assert(resolve(view)==&view);
    view._iosurface=&panel;
    view._baseMipLevel=1;
    assert(resolve(view,true)==&view);
    view._baseMipLevel=0;
    view._swizzle[0]=2;
    assert(resolve(view)==&view);
    view._swizzle[0]=0;
    view._nmPixelFormat=NM_FMT_BGRA8_UNORM_SRGB;
    assert(resolve(view)==&view);
    view._nmPixelFormat=logical._nmPixelFormat;
    view._parentTexture=&logical;
    assert(resolve(view)==&view);
    view._parentTexture=&physical;
    view._desc=&portrait;
    assert(resolve(view)==&view);
    view._desc=&landscape;
    landscape.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;
    assert(resolve(view)==&view);
    landscape.usage=0;
    assert(resolve(view)==&view && resolve(view,true)==&logical);
    landscape.usage=MTLTextureUsageShaderRead;
    assert(cb._opdViewAlias==2 && cb._opdViewCrop==2 && gNmCaiRedirHits==4);
    puts("PASS 014 Metal parent view, physical identity, format, usage, conflicts and crop selection");
    ++panel.seed;
    assert(resolve(view)==&view && resolve(view,true)==&view);
    cb._opdRotWrites.back().initialSeed=panel.seed;
    assert(resolve(view)==&logical);
    root._opdRot.begin();
    assert(resolve(view)==&view && resolve(view,true)==&view);
    cb._opdRotWrites.back().epoch=root._opdRot.epoch;
    assert(resolve(view)==&logical);
    cb._opdRotWrites.push_back({&logical,root._opdRot.epoch,panel.seed,false});
    assert(resolve(view)==&view);
    auto other=logical;
    cb._opdRotWrites.back()={&other,root._opdRot.epoch,panel.seed,true};
    assert(resolve(view)==&view);
    cb._opdRotWrites.pop_back();
    logical._gpuRotLogicalInit=false;
    assert(resolve(view)==&view);
    logical._gpuRotLogicalInit=true;
    assert(resolve(view)==&logical);
    puts("PASS 014 Metal seed changes, superseded epochs, discarded writes and wrapper ownership");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    test = Path(tmp) / "opd-views"
    sp.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++17", "-Wall", "-Wextra",
            "-Werror", "-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            "-I", metal, "-x", "c++", "-", "-o", test], input=code, text=True, check=True)
    sp.run([test], check=True)
