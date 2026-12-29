#!/usr/bin/env python3
"""Replay the 034 preflight, 036/037 encoder and dirty rectangle union together."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("usage: check-opd2404-render-037.py [build-dir]")
metal = Path(__file__).resolve().parents[3] / "metal/NativeMetal-fuxi"
objc = metal / "objc/NativeAdrenoMetalV2"
source = (objc / "NativeAdrenoMetalV2.mm").read_text()


def fragment(start, stop):
    assert source.count(start) == 1, start
    pos = source.index(start)
    return source[pos:source.index(stop, pos)].replace("__unsafe_unretained ", "").replace(
        "->_desc.", "->_desc->")


program = r"""
#include <cassert>
#include <atomic>
#include <cstdio>
#include <vector>
#include "OpdFrameState.h"
#include "native_metal/command_batch.h"
using NmV2RenderPipelineMrtExt = NmRenderPipelineMrtExtPayload;
using BOOL = bool;
constexpr auto nil = nullptr;
struct Desc { unsigned width=2120,height=3000; };
struct NMV2Texture {
    Desc *_desc;
    unsigned _gpuRotMode=0;
    struct { unsigned token_id=0; } _gpuRotPhysView;
    NMV2Texture *_parentTexture=nullptr;
    bool _framebufferOnly=false, _isCaiDisplayFramebuffer=false;
};
struct MTLScissorRect { uint64_t x,y,width,height; };
struct Slots { MTLScissorRect scissors[16]{}; };
struct Pipeline { NmV2RenderPipelineMrtExt _mrtExt{}; bool _hasMrtExt=true; };
struct Access { NMV2Texture *gpuRotTex; bool renderDamage=false; };
std::atomic<unsigned> gOpdRenderDmgHits035{0}, opdIgnoredStencil036{0};
"""
program += fragment("static inline NMV2Texture *nm_v2_texture_gpu_rot_root(", "\n}")
program += "\n}\n" + fragment("static inline uint32_t opdClipEnd017(", "\n}")
program += "\n}\n" + fragment("static inline bool opdNoPanelColor036(", "\n}")
program += "\n}\n#if OPD_RUNTIME_037\n"
program += fragment("struct OpdDamage037 {", "\n#endif")
program += "\n" + fragment("// Aggregate at endEncoding,", "\n#endif")
program += r"""
#endif
struct Encoder {
    bool _opdRetainedPanel036=false;
#if OPD_RUNTIME_037
    OpdDamage037 _opdDamage037{};
#endif
    uint8_t _writesGpuRotMask=0;
    unsigned _renderWidth=2120, _renderHeight=3000, _scissorCount=1;
    uint32_t _gpuRotPassMinX, _gpuRotPassMinY, _gpuRotPassMaxX, _gpuRotPassMaxY;
    uint64_t _opdRowsPass;
    NMV2Texture *_colorAttachments[8]{}, *_resolveAttachments[8]{};
    Slots slots{}, *_slots=&slots;
    Pipeline pipeline{}, *_pipeline=&pipeline;
    void draw(unsigned writes, unsigned channels, unsigned y, unsigned height) {
        const unsigned curColorWriteMask=writes;
        pipeline._mrtExt.mrts[0].color_write_mask=channels;
        slots.scissors[0]={0,y,_renderWidth,height};
"""
program += fragment("if (__builtin_expect(_writesGpuRotMask != 0u && _slots != nullptr, 0))",
                    "    return YES;\n}\n\n- (BOOL)_flushDrawState")
program += r"""
    }
    void finish() {
        if (!_writesGpuRotMask) return;
        uint8_t m=_writesGpuRotMask;
"""
program += fragment("const BOOL hasDirtyPixels = (_gpuRotPassMaxX", "        while (m != 0u)")
program += r"""
    }
};
enum Test { VIEW, DIRECT, DISPLAY, VIEW_FLAG, NO_FLAG, WRONG_ROOT, NO_ACCESS,
            WRONG_SIZE, NO_DESC, WRONG_MODE, NO_PHYS, OTHER_PROCESS, ARRAY,
            MSAA, RESOLVE, RESOLVE_COPY, MULTI, NONZERO_SLOT, CLEAR, DISCARD,
            LATE_CLEAR, INVALID_EXT, INVALID_FMT, EXTRA_SLOT, REFLECTED,
            COLOR_MASK, EMPTY, WRITES, ALL };

void replay(Test test, unsigned mask=0) {
    Desc d;
    NMV2Texture root{&d}, view{&d};
    root._gpuRotMode=3;
    root._gpuRotPhysView.token_id=1;
    root._isCaiDisplayFramebuffer=true;
    view._parentTexture=&root;
    if (test==DIRECT) { root._framebufferOnly=true; root._isCaiDisplayFramebuffer=false; }
    if (test==NO_FLAG || test==VIEW_FLAG) root._isCaiDisplayFramebuffer=false;
    if (test==VIEW_FLAG) view._framebufferOnly=true;
    if (test==WRONG_SIZE) --d.width;
    if (test==NO_DESC) root._desc=nil;
    if (test==WRONG_MODE) root._gpuRotMode=1;
    if (test==NO_PHYS) root._gpuRotPhysView.token_id=0;
    NMV2Texture *colorTextures[8]{}, *opdRoots028[8]{}, *candidateResolveTextures[8]{};
    const int i=test==NONZERO_SLOT;
    colorTextures[i]=(test==DIRECT || test==DISPLAY) ? &root : &view;
    opdRoots028[i]=nm_v2_texture_gpu_rot_root(colorTextures[i]);
    const unsigned derivedWidth=2120,derivedHeight=3000,renderArrayLen=1+(test==ARRAY),
        passSampleCount=test==MSAA ? 4:1, resolveMask=test==RESOLVE, ssResolveCount=test==RESOLVE_COPY,
        activeColorCount=1+(test==MULTI);
    auto nm_v2_is_cai_backboard=[&](){return test!=OTHER_PROCESS;};
    NmRenderPassBeginPayload rp{};
    rp.colors[i].load_action=test==CLEAR ? NM_LOAD_ACTION_CLEAR : NM_LOAD_ACTION_LOAD;
    rp.colors[i].store_action=test==DISCARD ? NM_STORE_ACTION_DONT_CARE : NM_STORE_ACTION_STORE;
    std::vector<Access> passAccesses;
    if (test!=NO_ACCESS) passAccesses.push_back({test==WRONG_ROOT ? &view:&root});
    Encoder e{}, *enc=&e;
"""
program += fragment("#if OPD_RUNTIME_037\n    bool opdDamageSlotZero037", "    // #510")
program += fragment("#if OPD_RUNTIME_034\n                    {\n                        NMV2Texture *dmgRot",
                    "#elif OPD_COMPOSITE_011")
program += r"""
#endif
    bool approved=test<=VIEW_FLAG || test>=LATE_CLEAR || test==NONZERO_SLOT;
    assert((!passAccesses.empty() && passAccesses.back().renderDamage)==approved);
    if (test==LATE_CLEAR) rp.colors[i].load_action=NM_LOAD_ACTION_CLEAR;
"""
program += fragment("enc->_writesGpuRotMask = 0u;", "        if ((colorTextures[i] &&")
program += r"""
    }
    const bool panel=OPD_RUNTIME_037 ? (approved && !i && test!=LATE_CLEAR) : test==DIRECT;
    assert(e._opdRetainedPanel036==panel);
    auto &mrt=e.pipeline._mrtExt;
    e.pipeline._hasMrtExt=test!=INVALID_EXT;
    mrt.mrt_count=test==EXTRA_SLOT ? 2:1;
    mrt.mrts[0].pixel_format=test==INVALID_FMT ? NM_FMT_NONE : NM_FMT_BGRA8_UNORM;
    const unsigned old=opdIgnoredStencil036.load();
    e.draw(test==REFLECTED || test==WRITES, test==WRITES ? 15:mask,0,3000);
    if (test!=EMPTY) e.draw(1,15,256,64);
    e.draw(0,0,0,3000);
    e.finish();
    if (test==DISCARD || test==NO_PHYS) {
        assert(!e._writesGpuRotMask && !e._opdRowsPass);
        return;
    }
    if (panel && (test<=VIEW_FLAG || test==EMPTY)) {
        assert(opdIgnoredStencil036==old+2);
        if (test==EMPTY) assert(!e._opdRowsPass && e._gpuRotPassMinY==UINT32_MAX);
        else assert(e._gpuRotPassMinY==256 && e._gpuRotPassMaxY==320 &&
                    e._opdRowsPass==opdRows017(256,320));
    } else {
        assert(!e._gpuRotPassMinY && e._gpuRotPassMaxY==3000);
        const bool clear=test==CLEAR || test==LATE_CLEAR;
        assert(e._opdRowsPass==(clear ? UINT64_MAX : opdRows017(0,3000)));
    }
}
int main() {
    for (int i=0;i<ALL;++i) {
        if (i==COLOR_MASK) for (unsigned m=1;m<=15;++m) replay(Test(i),m);
        else replay(Test(i));
#if OPD_RUNTIME_037
        if (i==VIEW_FLAG) {
            const auto &t=opdDamageTotals037;
            assert(t.states==12 && t.panel==12 && t.root==9);
            assert(t.zero==8 && t.single==8 && opdIgnoredStencil036==8);
            assert(t.passes==4 && !t.empty && !t.fullBox);
        }
#endif
    }
#if OPD_RUNTIME_037
    const auto &t=opdDamageTotals037;
    // 4 accepted roots/views, 3 invalid MRTs, 1 reflected write, 15 channel
    // masks, 1 empty pass and 1 ordinary writer. EMPTY has just two flushes.
    constexpr unsigned accepted=4+3+1+15+1+1;
    assert(t.states==(ALL+14-2)*3-1 && t.panel==accepted*3-1);
    assert(t.passes==accepted && t.empty==1 && t.fullBox==accepted-5);
    assert(t.zero==accepted*2-2 && t.single==accepted*2-2-6 && opdIgnoredStencil036==27);
#endif
    printf("PASS 03%d: %d panel, texture-view, scissor and channel-mask cases\n",6+OPD_RUNTIME_037,ALL+14);
}
"""
with tempfile.TemporaryDirectory(prefix="opd-damage-037-") as tmp:
    for v in (0, 1):
        binary = Path(tmp) / f"check-{v}"
        subprocess.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++20", "-O1",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-I", metal / "schema/include", "-I", objc,
                        *[f"-DOPD_RUNTIME_{n:03d}=1" for n in (17, 28, 34, 35, 36)],
                        f"-DOPD_RUNTIME_037={v}", "-x", "c++", "-", "-o", binary],
                       text=True, input=program, check=True)
        subprocess.run([binary], check=True)
if len(sys.argv) == 2:
    plugin = (Path(sys.argv[1]) / "work/metal/out/Plugin.o").read_bytes()
    assert b"nm-opd-damage37" in plugin and b"nm-opd-render36" in plugin
    print("PASS 037 staged encoder contains both telemetry groups")
