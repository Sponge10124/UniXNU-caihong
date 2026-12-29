#!/usr/bin/env python3
"""Replay direct panel sampling, IOSurface seed changes and deferred stores."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Run with assertions enabled and optionally a build directory")
metal = Path(__file__).resolve().parents[3] / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2"
source = (metal / "NativeAdrenoMetalV2.mm").read_text()


def fragment(first, after):
    assert source.count(first) == 1, first
    start = source.index(first)
    return source[start:source.index(after, start)].replace("__unsafe_unretained ", "").replace(
        "->_desc.", "->_desc->")


code = r"""
#include "OpdFrameState.h"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <mutex>
#include <vector>
#define NMV2_LOCK_RAW(lock) if (std::lock_guard<std::mutex> guard(lock); true)
#define os_log(...) ((void)0)
constexpr bool YES=true, NO=false;
constexpr auto nil=nullptr;
enum { NM_V2_OK=0, NM_STORE_ACTION_DONT_CARE=0, NM_STORE_ACTION_STORE=1 };
enum { NM_FMT_RGBA16_FLOAT=1, NM_FMT_BGRA8_UNORM=2,
       NM_FMT_BGRA8_UNORM_SRGB=3, MTLTextureType2D=4 };
std::atomic<uint64_t> gNmCaiRejUninit{0};
struct Surface { uint32_t seed=17; };
uint32_t IOSurfaceGetSeed(Surface *s) { return s->seed; }
struct NMV2IoSurfaceRoot {
    Surface *_iosurface;
    OpdRotationState _opdRot{};
    std::mutex _cachedGpuRotLock{};
};
struct Desc {
    unsigned width=2120, height=3000, textureType=MTLTextureType2D;
    unsigned mipmapLevelCount=1, arrayLength=1, sampleCount=1;
};
struct NMV2Texture {
    Desc *_desc;
    NMV2IoSurfaceRoot *_iosurfaceRoot;
    bool _gpuRotLogicalInit=true, _framebufferOnly=true;
    bool _borrowedGpuRotRes=true, _gpuRotDirtyForPhys=false;
    unsigned _gpuRotMode=3, _gpuRotPhysW=3000, _gpuRotPhysH=2120;
    unsigned _gpuRotPhysBpr=12032, _nmPixelFormat=NM_FMT_BGRA8_UNORM;
    struct { uint64_t gpu_va=1, size_bytes=12032u*2120; } _gpuRotPhysView{};
    struct { uint64_t relOffset=0, byteExtent=12032u*2120; } _gpuRotPhysRange{};
    void *_gpuRotPhysSyncedBatch=nullptr;
};
struct NMV2CommandBuffer {
    struct Write {
        NMV2Texture *texture;
        uint64_t epoch=0;
        uint32_t initialSeed=0;
        bool stored=true;
    };
    std::vector<Write> _opdRotWrites;
    unsigned _opdViewFlushFail=0;
    struct { unsigned count=0; NMV2Texture *firstObject=nullptr; } _pendingGpuRotPresentTextures{};
    NMV2Texture *_caiLogicalRotTex=nullptr;
};
using NMV2CmdPhysAccess=NMV2Texture *;
void nm_v2_append_texture_accesses(std::vector<NMV2CmdPhysAccess> &v, NMV2Texture *tex, bool rw) {
    assert(!rw);
    if (tex->_gpuRotPhysRange.byteExtent) v.push_back(tex);
}
"""
code += fragment("struct CaiSampleMap {", "static void nm_v2_log_cai_sample_mapped(")
code += r"""
static void checkStore(unsigned index, unsigned scenario) {
    Surface panel;
    NMV2IoSurfaceRoot root{&panel};
    Desc desc;
    NMV2Texture src{&desc,&root}, alias=src;
    NMV2CommandBuffer cb;
    [[maybe_unused]] auto *_cmdBuf=&cb;
    auto ticket=root._opdRot.begin();
    cb._opdRotWrites.push_back({&src,ticket,panel.seed,true});
    cb._pendingGpuRotPresentTextures={1,&src};
    cb._caiLogicalRotTex=&src;
    [[maybe_unused]] NMV2Texture *_colorAttachments[8]{}, *_resolveAttachments[8]{};
    _colorAttachments[index]=&src;
    [[maybe_unused]] unsigned _singleSampleResolveCount=scenario==10;
    uint8_t _writesGpuRotMask=uint8_t(1u<<index);
    [[maybe_unused]] uint8_t _opdDeferredDiscard=0;
    switch (scenario) {
        case 1: src._gpuRotDirtyForPhys=true; break;
        case 2: cb._opdRotWrites.insert(cb._opdRotWrites.begin(),{&alias}); break;
        case 3: cb._pendingGpuRotPresentTextures.count=2; break;
        case 4: cb._pendingGpuRotPresentTextures.firstObject=&alias; break;
        case 5: root._opdRot.begin(); break;
        case 6: ++panel.seed; break;
        case 7: cb._caiLogicalRotTex=&alias; break;
        case 8: src._gpuRotPhysSyncedBatch=&cb; break;
        case 9: _resolveAttachments[index]=&alias; break;
        case 11: _writesGpuRotMask|=uint8_t(1u<<((index+1)%8)); break;
        case 12: desc.sampleCount=4; break;
        case 13: src._borrowedGpuRotRes=false; break;
        case 14: src._gpuRotMode=1; break;
        case 15: src._framebufferOnly=false; break;
        case 16: desc.width=3000; desc.height=2120; break;
    }
    const auto originalMask=_writesGpuRotMask;
    const auto originalAlias=cb._caiLogicalRotTex;
    auto setter=[&](unsigned colorAttachmentIndex, unsigned mapped, int rc=NM_V2_OK){
        (void)colorAttachmentIndex; (void)mapped; (void)rc;
"""
code += fragment("#if OPD_RUNTIME_016\n    if (rc == NM_V2_OK && (_writesGpuRotMask", "\n}")
code += r"""
    };
    setter(index,NM_STORE_ACTION_DONT_CARE,scenario==17 ? -1 : 0);
    if (scenario==19 || scenario==20) setter(index,NM_STORE_ACTION_STORE);
    if (scenario==20) setter(index,NM_STORE_ACTION_DONT_CARE);
    if (scenario==21) setter(index,NM_STORE_ACTION_STORE,-1);
    [[maybe_unused]] const int rc=scenario==18 ? -1 : 0;
"""
code += fragment("#if OPD_RUNTIME_016\n        if (rc == NM_V2_OK && _opdDeferredDiscard)", "\n    }\n    if (_cmdBuf)")
code += r"""
    const bool applied=OPD_RUNTIME_016 && (scenario==0 || scenario==20 || scenario==21);
    assert(_writesGpuRotMask==(applied ? 0 : originalMask));
    assert(src._gpuRotLogicalInit==!applied && cb._opdRotWrites.back().stored==!applied);
    assert(cb._caiLogicalRotTex==(applied ? nil : originalAlias));
    assert(src._gpuRotDirtyForPhys==(scenario==1));
    assert(cb._pendingGpuRotPresentTextures.count==(scenario==3 ? 2u : 1u));
    if (scenario==2) assert(cb._opdRotWrites.front().stored);
    // A completion must never publish the discarded logical image.
    if (scenario==0 || scenario==19 || scenario==20 || scenario==21) {
        assert(root._opdRot.finish(ticket,panel.seed,panel.seed,cb._opdRotWrites.back().stored));
        assert(root._opdRot.canReuse(panel.seed)==!applied);
    }
}
int main() {
    for (unsigned i=0;i<8;++i)
        for (unsigned scenario=0;scenario<22;++scenario)
            checkStore(i,scenario);
    puts(OPD_RUNTIME_016 ? "PASS 016 deferred store, pending damage, aliases, resolve, supersession, repeated setters and failures"
                         : "PASS 015 control reproduced stale publication after deferred discard");
    for (unsigned t=0; t<128; ++t) {
        Surface panel;
        NMV2IoSurfaceRoot root{&panel}, other{&panel};
        Desc desc;
        NMV2Texture src{&desc,&root}, alias=src, different{&desc,&other};
        NMV2Texture *tex=&src, *physRotRoot=&src;
        NMV2CommandBuffer cb, *_cmdBuf=&cb;
        const bool texWritable=NO, caiCsMap=YES, caiFsMap=YES;
        auto ticket=root._opdRot.begin();
        assert(root._opdRot.finish(ticket,panel.seed,panel.seed,true));
        auto check=[&](bool stale, bool fail=false) {
            // The 015 control should still admit the obsolete logical image.
            if (!OPD_RUNTIME_016) stale=fail=false;
            CaiSampleMap caiFs{}, caiCs{};
            unsigned tracked=0;
            [[maybe_unused]] auto track=[&](const std::vector<NMV2CmdPhysAccess> &v) {
                assert(v.size()==1 && v[0]==tex);
                ++tracked;
                return !fail;
            };
"""
code += fragment("const bool caiZeroCopyFs = ", "                if (caiZeroCopyFs)")
code += r"""
            assert(caiZeroCopyFs==!stale && caiFs.any()==!stale);
            auto dispatch=[&](){
"""
code += fragment("bool latePhysical = false;", "            if (caiZeroCopyCs)").replace(
    "[_cmdBuf _recordCommandAccesses:physical allowSplit:NO outDidSplit:nullptr]", "track(physical)")
code += r"""
                assert(caiZeroCopyCs==!stale);
                return YES;
            };
            cb._opdViewFlushFail=0;
            assert(dispatch()==!fail && tracked==unsigned(stale));
            assert(cb._opdViewFlushFail==unsigned(fail) && caiCs.any()==!stale);
            assert(caiCs.read[t>>5]==(stale ? 0u : 1u<<(t&31u)));
        };
        check(false);
        assert(CaiSampleMap::eligible(t,false,tex,tex));
        ++panel.seed;  // update after CS preflight
        check(true);
        check(true,true);
        cb._opdRotWrites.push_back({&different}); check(true);
        cb._opdRotWrites.push_back({&alias}); check(false);
        cb._opdRotWrites.back().texture=tex; check(false);
        cb._opdRotWrites.clear();
        src._gpuRotDirtyForPhys=true; check(false); src._gpuRotDirtyForPhys=false;
        src._borrowedGpuRotRes=false; check(false); src._borrowedGpuRotRes=true;
        --src._gpuRotPhysView.size_bytes; check(false); ++src._gpuRotPhysView.size_bytes;
        src._gpuRotPhysRange.relOffset=1; check(false); src._gpuRotPhysRange.relOffset=0;
        src._gpuRotPhysW=2120; check(false); src._gpuRotPhysW=3000;
        src._nmPixelFormat=NM_FMT_RGBA16_FLOAT; check(false);
        src._gpuRotPhysBpr*=2; src._gpuRotPhysRange.byteExtent*=2; src._gpuRotPhysView.size_bytes*=2;
        check(true);
        ticket=root._opdRot.begin(); check(false);
        assert(root._opdRot.finish(ticket,panel.seed,panel.seed,true)); check(false);
        assert(!CaiSampleMap::eligible(t,true,tex,tex));
        src._gpuRotLogicalInit=false; assert(!CaiSampleMap::eligible(t,false,tex,tex));
    }
    puts(OPD_RUNTIME_016 ? "PASS 016 all FS/CS slots, post-retirement seed, writer aliases, dirty/in-flight, physical extent, tracking failure"
                         : "PASS 015 control reproduced stale direct samples");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    binary = Path(tmp) / "views"
    for enabled in (0, 1):
        subprocess.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++17", "-O1",
                        "-Wall", "-Wextra", "-Werror", f"-DOPD_RUNTIME_016={enabled}",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", metal,
                        "-x", "c++", "-", "-o", binary], input=code, text=True, check=True)
        subprocess.run([binary], check=True)

if len(sys.argv) == 2:
    bundle = Path(sys.argv[1]) / "work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal"
    linked = bundle.read_bytes()
    assert b"nm-opd-seed: stale=" in linked and b"nm-opd-store: applied=" in linked
    print("PASS 016 linked panel seed and deferred store markers")
