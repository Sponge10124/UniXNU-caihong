#!/usr/bin/env python3
"""Replay interleaved writes and early exports on the same rotated Metal texture."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("usage: check-opd2404-render-038.py [build-dir]")
objc = Path(__file__).resolve().parents[3] / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2"
source = (objc / "NativeAdrenoMetalV2.mm").read_text()


def fragment(start, stop):
    assert source.count(start) == 1, start
    pos = source.index(start)
    return source[pos:source.index(stop, pos)].replace("__unsafe_unretained ", "").replace(
        "->_desc.", "->_desc->")


# Compile the production dirty union, deferred discard guard, commit-time
# loop, and early-copy success arms. Only the ObjC/IOKit/GPU boundaries are
# fixtures. The 037 fixture must reproduce the missing B copy.
code = r"""
#include <atomic>
#include <cassert>
#include <cstdio>
#include <vector>
#include "OpdFrameState.h"
using BOOL=bool;
constexpr bool YES=true, NO=false;
constexpr auto nil=nullptr;
constexpr int NM_V2_OK=0, NM_STORE_ACTION_DONT_CARE=0;
#define NMV2_LOCK_RAW(x) if (true)
#define NMV2_LOCK(x) if (true)
struct NMV2IoSurfaceRoot {
    void *_iosurface=this;
    OpdRotationState _opdRot{};
};
unsigned IOSurfaceGetSeed(void *) { return 42; }
struct Resource { unsigned token_id=1, token_generation=1, token_kind=1, token_flags=1; };
struct Range { unsigned byteExtent=1; };
struct Desc { unsigned width=2120,height=3000,sampleCount=1; };
struct NMV2Texture {
    Desc desc{};
    Desc *_desc=&desc;
    Resource _res{}, _gpuRotPhysView{};
    Range _gpuRotPhysRange{};
    unsigned _gpuRotMode=3;
    bool _borrowedGpuRotRes=true, _framebufferOnly=true, _isCaiDisplayFramebuffer=false;
    bool _gpuRotLogicalInit=true;
    NMV2IoSurfaceRoot _root{};
    NMV2IoSurfaceRoot *_iosurfaceRoot=&_root;
#if !OPD_RUNTIME_038
    uint32_t _gpuRotDirtyMinX=0,_gpuRotDirtyMinY=0,_gpuRotDirtyMaxX=0,_gpuRotDirtyMaxY=0;
    uint64_t _opdRowsDirty=0;
    bool _gpuRotDirtyForPhys=false;
    void *_gpuRotPhysSyncedBatch=nullptr;
#endif
};
#if OPD_RUNTIME_038
"""
code += fragment("struct OpdTurnDamage038 {", "\n#endif")
code += r"""
#endif
struct NMV2CmdPhysAccess { void *shadow; Range range; Resource res; BOOL isWrite; };
struct NMV2CommandBuffer {
    void *_batch=this;
#if OPD_RUNTIME_038
    std::vector<OpdTurnDamage038> _opdTurnDamage038;
#endif
    struct RotWrite { NMV2Texture *texture; uint64_t epoch; unsigned initialSeed; bool stored; };
    std::vector<RotWrite> _opdRotWrites;
    NMV2Texture *_caiLogicalRotTex=nullptr;
    struct { unsigned count; NMV2Texture *firstObject; } _pendingGpuRotPresentTextures{};
    unsigned copies=0;
    bool lease=true, useTurn=true;
};
std::atomic<uint64_t> gNmRotLazyFlushes{0};
std::atomic<unsigned> gOpdFullDirtyHits035{0};
"""
code += fragment("#if OPD_RUNTIME_038\n// Lookups must not create entries",
                 "static inline NMV2Texture *nm_v2_texture_gpu_rot_root(")
code += fragment("static bool opdDiscardCleanPanel(", "\n}") + "\n}\n"
code += r"""
using CB=NMV2CommandBuffer;
using Tex=NMV2Texture;
bool nm_v2_emit_cai_turn_present(CB *cb, Tex *t) {
    assert(nm_v2_gpu_rot_damage(cb,t)->_gpuRotDirtyForPhys);
    if (cb->useTurn) ++cb->copies;
    return cb->useTurn;
}
static int failBlit=0;
int nm_v2_batch_blit_copy_texture_rotated(void *batch, ...) {
    if (!failBlit) ++static_cast<CB *>(batch)->copies;
    return failBlit;
}
static void present(CB *self,std::initializer_list<Tex *> rotTextures) {
    void *_batch=self->_batch;
    unsigned _opdTurnFallback=0;
    int _error=0;
"""
code += (fragment("for (NMV2Texture *nmTex in rotTextures)", "        const uint64_t pc = gNmRotPresents")
         .replace(" in rotTextures", " : rotTextures")
         .replace("[self _recordCommandAccesses:presentAcc allowSplit:!_inRenderPass outDidSplit:nullptr]",
                  "self->lease")
         .replace('nm_make_error(rotRc, @"presentDrawable GPU A2D rotation blit failed")', "rotRc"))
code += r"""
    }
}
// Extract the success-only transitions of the three early-export paths.
static void early(CB *_cmdBuf, Tex *physRotRoot, unsigned path, int rotRc) {
    Tex *rotSrc=physRotRoot;
"""
for index, name in enumerate(("copyFromTexture", "compute", "fragment")):
    anchor = source.index(f'@"{name}: panel sync failed"')
    arm = source[source.rindex("if (rotRc == NM_V2_OK) {", 0, anchor):anchor]
    arm = arm[:arm.index("gNmRotLazyFlushes.fetch_add")]
    code += f"    if (path=={index}) {{ {arm} }} }}\n"
code += r"""
}
static void preflight(CB *self,Tex *rotRoot,bool writesColor,unsigned store) {
    auto *dmgRot=rotRoot;
    struct Access { Tex *gpuRotTex; bool isWrite,renderDamage=false; };
    std::vector<Access> passAccesses{{rotRoot,writesColor}};
    constexpr int i=0, resolveMask=0, ssResolveCount=0, passSampleCount=1, renderArrayLen=1;
    struct { struct { unsigned store_action; } colors[1]; } rp{{{store}}};
    bool _inRenderPass=false;
"""
code += fragment("#if OPD_RUNTIME_038\n                        // Keep the physical hazard,",
                 "                        if (nm_v2_is_cai_backboard()")
code += "\n    const auto &a=passAccesses.back();\n"
code += fragment("if (a.isWrite && !_inRenderPass", "                    [_retainedObjects addObject:rotRoot]")
code += r"""
}
static void write(CB *c,Tex *t,unsigned y) {
    nm_v2_gpu_rot_mark_dirty(c,t,0,y,2120,y+64,opdRows017(y,y+64));
}
static bool dirty(CB *c,Tex *t) { return nm_v2_gpu_rot_damage(c,t)->_gpuRotDirtyForPhys; }
int main() {
    CB a,b;
    Tex t;
    write(&a,&t,64); write(&b,&t,256);
    present(&a,{&t});
    present(&b,{&t});
    assert(a.copies==1);
#if !OPD_RUNTIME_038
    assert(!b.copies);
    puts("PASS 037 control reproduces missing second export after encode A,B then commit A,B");
#else
    assert(b.copies==1);
    for (int k=0;k<2;k++) {
        CB first,second,read;
        write(&first,&t,0); write(&second,&t,256); write(&first,&t,128);
        auto x=*nm_v2_gpu_rot_damage(&first,&t), y=*nm_v2_gpu_rot_damage(&second,&t);
        assert(x._gpuRotDirtyMinY==0 && x._gpuRotDirtyMaxY==192 && x._opdRowsDirty==5);
        assert(y._gpuRotDirtyMinY==256 && y._gpuRotDirtyMaxY==320 && y._opdRowsDirty==16);
        preflight(&read,&t,false,1);
        present(&read,{&t});
        assert(!read.copies && read._opdTurnDamage038.empty());
        CB *p=k?&first:&second, *q=k?&second:&first;
        present(p,{&t}); assert(!dirty(p,&t) && dirty(q,&t));
        present(q,{&t}); assert(first.copies==1 && second.copies==1);
    }
    for (unsigned k=0;k<3;++k) {
        CB x,y;
        write(&x,&t,0); write(&y,&t,64);
        early(&x,&t,k,-1); assert(dirty(&x,&t));
        early(&x,&t,k,0); assert(!dirty(&x,&t) && dirty(&y,&t));
        assert(nm_v2_gpu_rot_damage(&x,&t)->_gpuRotPhysSyncedBatch==x._batch);
        assert(!nm_v2_gpu_rot_damage(&y,&t)->_gpuRotPhysSyncedBatch);
        present(&x,{&t}); assert(x.copies==0);
        write(&x,&t,512);
        const auto &entry=*nm_v2_gpu_rot_damage(&x,&t);
        assert(entry._opdRowsDirty==256 && !entry._gpuRotPhysSyncedBatch);
        present(&y,{&t}); present(&x,{&t});
        assert(x.copies==1 && y.copies==1);
    }
    CB d, prior;
    write(&prior,&t,128);
    preflight(&d,&t,true,NM_STORE_ACTION_DONT_CARE);
    assert(!dirty(&d,&t) && d._opdTurnDamage038.empty());
    preflight(&prior,&t,true,NM_STORE_ACTION_DONT_CARE);
    assert(nm_v2_gpu_rot_damage(&prior,&t)->_opdRowsDirty==4);
    d._opdRotWrites.push_back({&t,t._root._opdRot.begin(),42,true});
    d._pendingGpuRotPresentTextures={1,&t};
    d._caiLogicalRotTex=&t;
    assert(opdDiscardCleanPanel(&d,&t) && !d._opdRotWrites[0].stored);
    present(&d,{&t}); assert(d.copies==0 && dirty(&prior,&t));
    prior._opdRotWrites.push_back({&t,t._root._opdRot.begin(),42,true});
    prior._pendingGpuRotPresentTextures={1,&t};
    prior._caiLogicalRotTex=&t;
    assert(!opdDiscardCleanPanel(&prior,&t));
    present(&prior,{&t}); assert(prior.copies==1);
    CB f;
    preflight(&f,&t,true,1);
    assert(nm_v2_gpu_rot_damage(&f,&t)->_opdRowsDirty==UINT64_MAX);
    f.lease=false; present(&f,{&t}); assert(dirty(&f,&t) && !f.copies);
    f.lease=true; f.useTurn=false; failBlit=-1;
    present(&f,{&t}); assert(dirty(&f,&t) && !f.copies);
    failBlit=0; present(&f,{&t}); assert(!dirty(&f,&t) && f.copies==1);
    CB many;
    Tex textures[64]{};
    for (auto &tex:textures) write(&many,&tex,0);
    for (auto &tex:textures) {
        assert(dirty(&many,&tex));
        present(&many,{&tex});
        assert(!dirty(&many,&tex));
    }
    assert(many.copies==64);
    puts("PASS 038 isolated CB regions, read-only, 3 early paths, rewritten regions, discard, failure and 64 roots");
#endif
}
"""
with tempfile.TemporaryDirectory(prefix="opd-turn-038-") as tmp:
    for v in (0, 1):
        binary = Path(tmp) / f"check-{v}"
        subprocess.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++20", "-O1",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-I", objc, "-DOPD_COMPOSITE_011=1",
                        *[f"-DOPD_RUNTIME_{n:03d}=1" for n in (17, 34, 35, 36, 37)],
                        f"-DOPD_RUNTIME_038={v}", "-x", "c++", "-", "-o", binary],
                       text=True, input=code, check=True)
        subprocess.run([binary], check=True)
if len(sys.argv) == 2:
    plugin = (Path(sys.argv[1]) / "work/metal/out/Plugin.o").read_bytes()
    assert b"_opdTurnDamage038" in plugin and b"nm-opd-damage37" in plugin
    print("PASS 038 staged encoder contains command-buffer damage state")
