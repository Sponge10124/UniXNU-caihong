#!/usr/bin/env python3
"""OPD2404 22G100 / 015. Replay real Metal selection logic, then verify staged markers."""
from pathlib import Path
import subprocess as sp
import sys
import runpy
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Run with assertions enabled and optionally a build directory")
metal = Path(__file__).resolve().parents[3] / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2"
source = (metal / "NativeAdrenoMetalV2.mm").read_text()


def fragment(first, after):
    assert source.count(first) == 1
    start = source.index(first)
    body = source[start:source.index(after, start)]
    return body.replace("__unsafe_unretained ", "").replace("->_desc.", "->_desc->")


code = r"""
#include "OpdFrameState.h"
#include <cassert>
#include <cstdio>
#include <mutex>
#include <vector>
#define NMV2_LOCK_RAW(lock) if (std::lock_guard<std::mutex> guard(lock); true)
#define OPD_RUNTIME_014 1
#define OPD_RUNTIME_015 1
using BOOL = bool;
constexpr bool YES=true, NO=false;
enum { NM_LAYOUT_LINEAR=0, NM_FMT_BGRA8_UNORM=2 };
struct Surface { unsigned id=8, seed=3; };
unsigned IOSurfaceGetID(Surface *p) { return p->id; }
unsigned IOSurfaceGetSeed(Surface *p) { return p->seed; }
struct NMV2IoSurfaceRoot {
    Surface *_iosurface=nullptr;
    OpdRotationState _opdRot;
    std::mutex _cachedGpuRotLock;
};
struct Desc { unsigned width=3000, height=2120; };
struct NMV2Texture {
    Desc *_desc=nullptr;
    Surface *_iosurface=nullptr;
    NMV2IoSurfaceRoot *_iosurfaceRoot=nullptr;
    bool _borrowedGpuRotRes=true, _gpuRotLogicalInit=true;
    bool _framebufferOnly=true, _gpuRotDirtyForPhys=true;
    void *_gpuRotPhysSyncedBatch=nullptr;
    unsigned _gpuRotPhysW=2120, _gpuRotPhysH=3000, _gpuRotMode=3;
    unsigned _gpuRotPhysBpr=8704, _layout=NM_LAYOUT_LINEAR;
    unsigned _nmPixelFormat=NM_FMT_BGRA8_UNORM, _bufferOffset=0, _bytesPerRow=12032;
    struct { uint64_t gpu_va=1, size_bytes=2120*12032; } _res{};
};
struct NMV2CommandBuffer {
    struct Write { NMV2Texture *texture; uint64_t epoch; unsigned initialSeed; bool stored; };
    std::vector<Write> _opdRotWrites;
    unsigned _opdReverseReads=0, _opdReverseSkipped=0, _opdViewFlushFail=0;
    void *_batch=nullptr;
};
static bool backboard=true;
static bool nm_v2_is_cai_backboard() { return backboard; }
"""
code += fragment("static inline BOOL nm_v2_textures_share_iosurface(",
                 "static inline NMV2Texture *nm_v2_cai_resolve_backdrop_tex(")
code += r"""
// Keep the production slot walk and late fallback. Model the API boundary
// by counting physical range registrations and injecting a tracking failure.
using NMV2CmdPhysAccess = NMV2Texture *;
constexpr auto nil=nullptr;
struct CaiSampleMap {
    static bool eligible(unsigned, bool, NMV2Texture *, NMV2Texture *) { return false; }
};
static NMV2Texture *nm_v2_texture_sample_gpu_rot_root(NMV2Texture *t, bool write) {
    return write ? nullptr : t;
}
static void nm_v2_append_texture_accesses(std::vector<NMV2CmdPhysAccess> &v,NMV2Texture *t,bool) {
    v.push_back(t);
}
static void checkDispatch(unsigned slot, unsigned scenario) {
    NMV2CommandBuffer cb, *_cmdBuf=&cb;
    NMV2IoSurfaceRoot root;
    Surface surface, alias;
    Desc desc;
    root._iosurface=&surface;
    cb._batch=&cb;
    NMV2Texture src{&desc,&surface,&root}, dst{&desc,&alias,&root};
    cb._opdRotWrites.push_back({&src,root._opdRot.begin(),surface.seed,true});
    struct Decl { unsigned count; } _declaredResources{scenario==1};
    struct Pipeline { bool _usesArgbufSlots; } pipeline{scenario==2}, *_pipeline=&pipeline;
    NMV2Texture *_boundTextures[128]{};
    const unsigned other=127-slot;
    _boundTextures[slot]=&src;
    uint64_t masks[2]{};
    masks[slot>>6] = 1ULL << (slot&63u);
    if (scenario==3 || scenario==4) {
        masks[other>>6] |= 1ULL << (other&63u);
        _boundTextures[other]=&dst;
        if (scenario==4) ++alias.id;
    }
    if (scenario==5) {
        src._gpuRotDirtyForPhys=false;
        src._gpuRotPhysSyncedBatch=cb._batch;
    }
    const auto _csTexMaskLo=masks[0], _csTexMaskHi=masks[1];
    uint64_t opdPendingLogical[2]{};
    const bool caiCsAccSkip=true;
    auto computeTexWritable=[&](NMV2Texture *, unsigned t){return t==other;};
    std::vector<NMV2CmdPhysAccess> _scratchPhysAcc;
"""
code += fragment("auto opdPrepareLogical = ", "        const uint32_t openClShiftAcc").replace("};\n#endif", "};", 1)
code += r"""
    unsigned activePhysical=0;
    for (auto *r:_scratchPhysAcc) if (r==&src) ++activePhysical;
    if (scenario==5) cb._batch=&root;
    if (scenario==6 || scenario==7) ++surface.seed;
    auto track=[&](const std::vector<NMV2CmdPhysAccess> &v){
        assert(v.size()==1 && v[0]==&src);
        ++activePhysical;
        return scenario!=7;
    };
    const unsigned t=slot;
    NMV2Texture *tex=&src, *physRotRoot=tex;
    const bool texWritable=false;
    auto pack=[&](){
"""
code += fragment("if (opdPendingLogical[t >> 6]", "#endif").replace(
    "[_cmdBuf _recordCommandAccesses:physical allowSplit:NO outDidSplit:nullptr]", "track(physical)")
code += r"""
        return YES;
    };
    const bool logical=(scenario==0 || scenario==4);
    assert(pack()==(scenario!=7));
    assert((physRotRoot==nullptr)==logical);
    assert(activePhysical==unsigned(!logical));
    assert(cb._opdViewFlushFail==unsigned(scenario==7));
}
int main() {
    for (unsigned i=0; i<128u; ++i)
        for (unsigned scenario=0; scenario<8; ++scenario) checkDispatch(i, scenario);
    puts("PASS 015 all 128 compute slots, opaque bindings, writable aliases, split, seed and fallback failure");
    // All nonempty vertical intervals, all horizontal ends and both pixel sizes.
    for (unsigned lo=0; lo<3000; ++lo) {
        for (unsigned hi=lo+1; hi<=3000; ++hi) {
            const auto old=opdTurnGrid(3,0,lo,2120,hi);
            const auto g=opdRegionGrid(3,0,lo,2120,hi);
            const unsigned end=g.row ? g.row+g.y*32 : (g.y==94 ? 3000 : g.y*32);
            assert(g.x==67 && g.y>0 && g.y<=old.y && g.row<=lo && !(g.row%8));
            assert(end>=hi && end<=3000);
            for (unsigned bpp : {4u,8u}) {
                const unsigned src=((end-1u)*2128u+2120u)*bpp;
                const unsigned dst=(2119u*3008u+end)*bpp;
                assert(src <= (2999u*2128u+2120u)*bpp && dst <= (2119u*3008u+3000u)*bpp);
                assert((g.row*bpp)%(2*bpp)==0);
            }
        }
    }
    for (unsigned x=1; x<=2120; ++x) {
        const auto g=opdRegionGrid(3,x-1,2999,x,3000);
        assert(g.y==1 && g.row==2968 && g.x*32>=x && (g.x-1)*32<x);
    }
    for (auto g : {opdRegionGrid(1,5,800,30,810), opdRegionGrid(3,0,800,1,800),
                   opdRegionGrid(3,0,800,1,UINT32_MAX), opdRegionGrid(3,2,8,2,40),
                   opdRegionGrid(3,1,7,UINT32_MAX,40), opdRegionGrid(3,0,0,2120,3000)})
        assert(g.row==0 && g.x==67 && g.y==94);
    puts("PASS 015 4501500 vertical regions, 2120 horizontal ends, two pitches, bounds and fallback");
    NMV2CommandBuffer cb;
    cb._batch=&cb;
    NMV2IoSurfaceRoot root;
    Surface surface, alias;
    Desc desc;
    root._iosurface=&surface;
    NMV2Texture tex{&desc,&surface,&root}, view{&desc,&alias,&root};
    NMV2Texture *colors[8]{}, *resolves[8]{};
    auto read=[&](){return opdReverseRead(&cb,&tex,&tex,colors,resolves);};
    assert(!read());
    cb._opdRotWrites.push_back({&tex,root._opdRot.begin(),surface.seed,true});
    assert(read() && opdReverseRead(&cb,&tex,&tex,nullptr,nullptr));
    assert(!opdReverseRead(&cb,&view,&tex,nullptr,nullptr));
    colors[7]=&tex; assert(!read()); colors[7]=nullptr;
    resolves[6]=&view; assert(!read()); resolves[6]=nullptr;
    backboard=false; assert(!read()); backboard=true;
    tex._gpuRotPhysBpr=8480; assert(!read()); tex._gpuRotPhysBpr=8704;
    tex._gpuRotPhysW=3000; assert(!read()); tex._gpuRotPhysW=2120;
    tex._gpuRotPhysH=2120; assert(!read()); tex._gpuRotPhysH=3000;
    tex._gpuRotMode=1; assert(!read()); tex._gpuRotMode=3;
    tex._borrowedGpuRotRes=false; assert(!read()); tex._borrowedGpuRotRes=true;
    tex._gpuRotLogicalInit=false; assert(!read()); tex._gpuRotLogicalInit=true;
    tex._gpuRotDirtyForPhys=false; assert(!read());
    tex._gpuRotPhysSyncedBatch=cb._batch;
    assert(opdReverseRead(&cb,&tex,&tex,nullptr,nullptr,true));
    cb._batch=&tex; assert(!read()); // batch split after collection
    cb._batch=&cb; assert(read());   // same stored pixels after physical export
    tex._gpuRotPhysSyncedBatch=cb._batch=nullptr; assert(!read());
    cb._batch=&cb; tex._gpuRotDirtyForPhys=true;
    tex._res.size_bytes=2119ull*12032+11999; assert(!read()); ++tex._res.size_bytes;
    cb._opdRotWrites.back().stored=false; assert(!read()); cb._opdRotWrites.back().stored=true;
    ++surface.seed; assert(!read()); --surface.seed; assert(read());
    root._opdRot.begin(); assert(!read());
    assert(cb._opdReverseReads==4 && cb._opdReverseSkipped>0);
    puts("PASS 015 reverse CS/FS selection, bounds, feedback, discard, seed and newer writer");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    test = Path(tmp) / "opd-regions"
    sp.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++17", "-Wall", "-Wextra",
            "-Werror", "-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            "-I", metal, "-x", "c++", "-", "-o", test], input=code, text=True, check=True)
    sp.run([test], check=True)
if len(sys.argv) == 2:
    out = Path(sys.argv[1])
    kernel = (out / "kernel.macho").read_bytes()
    bundle = (out / "work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal").read_bytes()
    audio = (out / "hal/ShengAudio.driver/ShengAudio").read_bytes()
    assert b"cai-motion-reg: first=" in kernel and b"cai-iris-root: prep=" in kernel
    assert b"nm-opd-region: saved=" in bundle and b"nm-opd-sync: reason=" in bundle
    assert b"opd-mic-read: object=" in audio and b"opd-mic-size: object=" in audio
    print("PASS 015 linked motion, Iris, Metal and HAL markers")

# Only aggregate the specific numeric markers. Errors from other processes,
# malformed fields and unrelated private text must not affect the output.
summarize = runpy.run_path(str(Path(__file__).with_name("report-opd2404-22G100.py")))["summarize"]
result = summarize([
    "kernel[0] cai-motion-reg: first=1/3/1/3 settled=255/255/127/127",
    "kernel[0] cai-iris-root: prep=7 audit=-1 pub=-1 status=7 initial=1 after=1 owner=1",
    "audiomxd[1] opd-mic-read: object=12 selector=1936945763 capacity=4 returned=4 total=16",
    "audiomxd[1] opd-mic-size: object=16 selector=1935893353 capacity=0 qualifier=0",
    "backboardd[2] nm-opd-region: saved=6231 reverse=1 skip=0 private=1234",
    "unrelated[3] Code=561211770 hasInput=YES, hasInputDevice=NO",
    "audiomxd[1] Code=561211770",
    "backboardd[2] hwType,0,formFactor,0",
])
assert result["observed_line_counts"] == {"motion_hw_unknown":1, "audio_property_size_error":1}
fields = result["last_driver_fields"]
assert fields["nm-opd-region"] == {"saved":"6231", "reverse":"1", "skip":"0"}
assert fields["cai-motion-reg"]["settled"] == "255/255/127/127"
assert fields["cai-iris-root"]["audit"] == "-1" and fields["cai-iris-root"]["owner"] == "1"
assert fields["opd-mic-read"]["returned"] == "4" and fields["opd-mic-size"]["capacity"] == "0"
print("PASS 015 motion model, Iris stages, short mic reads, render samples and log isolation")
