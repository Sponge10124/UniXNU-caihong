#!/usr/bin/env python3
"""Replay 016/017 attachment, crop and reflected texture choices with Metal fixtures."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Run with assertions enabled and optionally a build directory")
metal = Path(__file__).resolve().parents[3] / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2"
source = (metal / "NativeAdrenoMetalV2.mm").read_text()


def fragment(start, end):
    assert source.count(start) == 1, start
    pos = source.index(start)
    return source[pos:source.index(end, pos)].replace("__unsafe_unretained ", "").replace(
        "->_desc.", "->_desc->")


code = r"""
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
using BOOL = bool;
constexpr bool YES=true, NO=false;
[[maybe_unused]] constexpr auto nil=nullptr;
enum { NM_LAYOUT_LINEAR, NM_LAYOUT_TILED_6_3, NM_FMT_BGRA8_UNORM, MTLTextureType2D };
enum { NM_LOAD_ACTION_LOAD, NM_LOAD_ACTION_DONT_CARE, NM_LOAD_ACTION_CLEAR };
struct Surface { unsigned id=8, seed=3; };
unsigned IOSurfaceGetID(Surface *p) { return p->id; }
unsigned IOSurfaceGetSeed(Surface *p) { return p->seed; }
struct NMV2IoSurfaceRoot {
    Surface *_iosurface=nullptr;
    OpdRotationState _opdRot;
    std::mutex _cachedGpuRotLock;
};
struct Desc {
    unsigned width=3000, height=2120, textureType=MTLTextureType2D;
    unsigned sampleCount=1, arrayLength=1, mipmapLevelCount=1;
};
struct NMV2Texture {
    Desc *_desc;
    Surface *_iosurface=nullptr;
    NMV2IoSurfaceRoot *_iosurfaceRoot=nullptr;
    NMV2Texture *_parentTexture=nullptr;
    bool _gpuRotLogicalInit=true, _framebufferOnly=true, _borrowedGpuRotRes=true;
    bool _needsGpuClearOnFirstUse=false, _parentBuffer=false, _isBufferShadow=false;
    bool _gpuRotDirtyForPhys=true;
    void *_gpuRotPhysSyncedBatch=nullptr;
    unsigned _baseMipLevel=0, _baseArrayLayer=0, _gpuRotPhysW=2120, _gpuRotPhysH=3000;
    unsigned _gpuRotMode=3, _gpuRotPhysBpr=8704, _layout=NM_LAYOUT_LINEAR;
    unsigned _nmPixelFormat=NM_FMT_BGRA8_UNORM, _bufferOffset=0, _bytesPerRow=12032;
    struct { uint64_t gpu_va=1, size_bytes=2120*12032; } _res{};
    struct { uint64_t gpu_va=2, size_bytes=3000*8704; } _gpuRotPhysView{};
    struct { uint64_t relOffset=0, byteExtent=3000*8704; } _gpuRotPhysRange{};
};
struct NMV2CommandBuffer {
    struct Write { NMV2Texture *texture; uint64_t epoch; unsigned initialSeed; bool stored; };
    std::vector<Write> _opdRotWrites;
    unsigned _opdReverseReads=0, _opdReverseSkipped=0;
    void *_batch=nullptr;
};
static bool nm_v2_is_cai_backboard(){return true;}
"""
code += fragment("static inline BOOL nm_v2_textures_share_iosurface(",
                 "static inline NMV2Texture *nm_v2_cai_resolve_backdrop_tex(")
code += r"""
using NMV2CmdPhysAccess=NMV2Texture *;
struct CaiSampleMap {
    // The fixed 2119 edge belongs to the forward (2120-wide) panel only.
    static bool eligible(unsigned, bool, NMV2Texture *tex, NMV2Texture *) {
        return tex->_desc->width==2120 && tex->_desc->height==3000;
    }
};
static NMV2Texture *nm_v2_texture_sample_gpu_rot_root(NMV2Texture *t, bool write) {
    return write ? nullptr : t;
}
static void nm_v2_append_texture_accesses(std::vector<NMV2CmdPhysAccess> &v,NMV2Texture *t,bool) {
    v.push_back(t);
}
static void backdrop(unsigned slot, unsigned scenario) {
    NMV2CommandBuffer cb,*_cmdBuf=&cb;
    cb._batch=&cb;
    NMV2IoSurfaceRoot root;
    Surface surf;
    root._iosurface=&surf;
    const unsigned scale=1u<<(slot&3);
    Desc input, output{2120/scale,3000/scale};
    NMV2Texture src{&input,&surf,&root}, dst{&output}, second{&output};
    dst._res.gpu_va=3;
    dst._gpuRotPhysW=0;
    second._res.gpu_va=4;
    second._gpuRotPhysW=0;
    cb._opdRotWrites.push_back({&src,root._opdRot.begin(),surf.seed,true});
    struct Decl { unsigned count=0; } _declaredResources;
    struct Pipeline { bool _usesArgbufSlots=false, _hasBindingReflection=true; } pipe,*_pipeline=&pipe;
    NMV2Texture *_boundTextures[128]{},*colors[8]{},*resolves[8]{};
    uint64_t masks[2]{};
    auto bind=[&](unsigned i,NMV2Texture *t) {
        _boundTextures[i]=t;
        masks[i>>6]|=1ULL<<(i&63);
    };
    bind(slot,&src);
    bind(127-slot,&dst);
    colors[slot&7]=&dst;
    switch(scenario) {
        case 1:std::swap(output.width,output.height);break;
        case 2:--output.height;break;
        case 3:dst._parentBuffer=true;break;
        case 4:dst._res.gpu_va=src._res.gpu_va;break;
        case 5:dst._baseMipLevel=1;break;
        case 6:dst._baseArrayLayer=1;break;
        case 7:--src._gpuRotPhysView.size_bytes;break;
        case 8:src._gpuRotPhysRange.relOffset=4;break;
        case 9:src._gpuRotPhysRange.byteExtent=128;break;
        case 10:output.sampleCount=2;break;
        case 11:output.arrayLength=2;break;
        case 12:bind(slot^64u,&second);colors[(slot+1)&7]=&second;break;
        case 13:resolves[0]=&second;pipe._hasBindingReflection=false;break;
        case 14:src._gpuRotDirtyForPhys=false; src._gpuRotPhysSyncedBatch=cb._batch;break;
        case 15:++surf.seed;break;
        case 16:dst._iosurface=&surf;break;
        case 17:cb._opdRotWrites.back().stored=false;break;
        case 18:root._opdRot.begin();break;
        case 19:src._gpuRotDirtyForPhys=false;break;
    }
    const bool logical=scenario<15 && !(OPD_RUNTIME_017 && (scenario==0 || scenario==14));
    assert(opdReverseRead(&cb,&src,&src,colors,resolves)==logical);
    const auto _csTexMaskLo=masks[0], _csTexMaskHi=masks[1];
    uint64_t opdPendingLogical[2]{};
    const bool caiCsAccSkip=true;
    auto computeTexWritable=[&](NMV2Texture *, unsigned t){return t!=slot;};
    std::vector<NMV2CmdPhysAccess> _scratchPhysAcc;
#if OPD_RUNTIME_015
"""
code += fragment("auto opdPrepareLogical = ", "        const uint32_t openClShiftAcc")
code += r"""
    assert(bool((opdPendingLogical[slot>>6]>>(slot&63))&1)==logical);
    assert(std::count(_scratchPhysAcc.begin(),_scratchPhysAcc.end(),&src)==!logical);
}
static void firstUse(unsigned slot,int action,bool begin,bool viewFirst) {
    Desc desc;
    NMV2Texture owner{&desc};
    owner._layout=NM_LAYOUT_TILED_6_3;
    NMV2Texture view=owner,sibling=owner;
    owner._needsGpuClearOnFirstUse=true;
    view._parentTexture=&owner;
    sibling._parentTexture=&view;
    auto render=[&](NMV2Texture *target, int load, bool success) {
        NMV2Texture *colorTextures[8]{};
        colorTextures[slot]=target;
        struct Attachment { int load_action; unsigned clear_value[4]={1,2,3,4}; };
        struct Pass { Attachment colors[8]{}; } rp;
        rp.colors[slot].load_action=load;
"""
code += fragment("// GPU fast-clear newly-popped pooled >4 MiB", "// Portrait GPU-rotated IOSurface coherence:")
code += r"""
        if (success) {
"""
code += fragment("// Keep the first-use clear armed", "// Only the current command buffer can use")
code += r"""
        }
        if (rp.colors[slot].load_action!=load)
            for (auto channel:rp.colors[slot].clear_value) assert(channel==0);
        else assert(rp.colors[slot].clear_value[0]==1);
        return rp.colors[slot].load_action;
    };
    const bool recognizes=OPD_RUNTIME_017 || !viewFirst;
    assert(render(viewFirst ? &sibling : &owner,action,begin)==
           ((action==NM_LOAD_ACTION_DONT_CARE && recognizes)?NM_LOAD_ACTION_CLEAR:action));
    assert(owner._needsGpuClearOnFirstUse==(!begin || !recognizes));
    if (!begin) assert(render(&owner,NM_LOAD_ACTION_DONT_CARE,true)==NM_LOAD_ACTION_CLEAR);
    assert(render(&view,NM_LOAD_ACTION_DONT_CARE,true)==NM_LOAD_ACTION_DONT_CARE);
#if OPD_RUNTIME_017
    owner._needsGpuClearOnFirstUse=true;
    sibling._baseMipLevel=1;
    assert(opdClearOwner017(&sibling)==&sibling);
    sibling._baseMipLevel=0; ++sibling._res.gpu_va;
    assert(opdClearOwner017(&sibling)==&sibling);
    sibling._res.gpu_va=owner._res.gpu_va; ++sibling._bytesPerRow;
    assert(opdClearOwner017(&sibling)==&sibling);
#endif
}
struct MTLScissorRect { uint64_t x,y,width,height; };
static void damage() {
    struct Slots { MTLScissorRect scissors[16]{}; } slots,*_slots=&slots;
    unsigned _scissorCount=1,_renderWidth=2120,_renderHeight=3000,_writesGpuRotMask=1;
    uint32_t _gpuRotPassMinX=UINT32_MAX, _gpuRotPassMinY=UINT32_MAX;
    uint32_t _gpuRotPassMaxX=0,_gpuRotPassMaxY=0;
#if OPD_RUNTIME_017
    uint64_t _opdRowsPass=0;
#endif
    auto commit=[&](){
"""
code += fragment("if (__builtin_expect(_writesGpuRotMask != 0u && _slots != nullptr, 0))",
                 "    return YES;\n}\n\n- (BOOL)_flushDrawState")
code += r"""
    };
    slots.scissors[0]={17,101,UINT64_MAX,UINT64_MAX}; commit();
    assert(_gpuRotPassMinX==17 && _gpuRotPassMinY==101);
    assert(_gpuRotPassMaxX==(OPD_RUNTIME_017?2120u:16u));
    assert(_gpuRotPassMaxY==(OPD_RUNTIME_017?3000u:100u));
#if OPD_RUNTIME_017
    assert(_opdRowsPass==opdRows017(101,3000));
    slots.scissors[0]={UINT64_MAX,3000,15,20};commit();
    assert(_gpuRotPassMinX==17 && _gpuRotPassMaxX==2120);
    for(unsigned extent:{2120u,3000u})for(unsigned start=0;start<=extent+1;++start)
      for(uint64_t len:{0ULL,1ULL,31ULL,3000ULL,0xffffffffULL,0x100000000ULL,~0ULL}) {
        const auto end=std::min<__uint128_t>(extent,__uint128_t(start)+len);
        assert(opdClipEnd017(start,len,extent)==end);
      }
#endif
}
int main(){
    for(unsigned t=0;t<128;++t)for(unsigned scenario=0;scenario<20;++scenario)
        backdrop(t,scenario);
    for(unsigned slot=0;slot<8;++slot)for(int action=0;action<=2;++action)
      for(bool begin:{false,true})for(bool view:{false,true})
        firstUse(slot,action,begin,view);
    damage();
    puts(OPD_RUNTIME_017?"PASS 017 portrait offscreen FS/CS, physical tracking, clear ownership and clipped damage"
                        :"PASS 016 control reproduces reverse landscape binding, missed view clear and wrapped damage");
}
"""

with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "views"
    for enabled in (0, 1):
        subprocess.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++17", "-O1",
                        "-Wall", "-Wextra", "-Werror", "-DOPD_RUNTIME_016=1",
                        f"-DOPD_RUNTIME_017={enabled}", "-fsanitize=address,undefined",
                        "-fno-sanitize-recover=all", "-I", metal, "-x", "c++", "-", "-o", exe],
                       input=code, text=True, check=True)
        subprocess.run([exe], check=True)

if len(sys.argv) == 2:
    bundle = Path(sys.argv[1]) / "work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal"
    linked = bundle.read_bytes()
    portrait = b"nm-opd-sample20: cs=" if b"-ca-uv513-opd020" in linked else b"nm-opd-portrait: cs="
    assert portrait in linked and b"nm-opd-first-view: clears=" in linked
    print("PASS 017 linked portrait and first attachment markers")
