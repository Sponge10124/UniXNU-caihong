#!/usr/bin/env python3
"""Exercise the PM4 scissor decision with a depth and a separate stencil plane."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("usage: check-opd2404-stencil-028.py [build-dir]")
native = Path(__file__).resolve().parents[3] / "metal/NativeMetal-fuxi"
pm4 = native/"cpp/pm4-a740"
source = (pm4/"src/emitter.cpp").read_text()


def extract(start, end, text=source):
    assert text.count(start) == 1, start
    pos = text.index(start)
    return text[pos:text.index(end, pos)]


program = r"""
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <utility>
#include "pm4_a740/gmem_a740.h"
#include "pm4_a740/ubwc_a740.h"
// Synthetic attachments use tiled layout. An invalid separate UBWC plane
// must disable clipping rather than taking alignment from the depth plane.
extern "C" NmEmitStatus nm_a740_resolve_att_ubwc4(const NmRenderPassAttachmentDesc *,
    uint32_t, uint64_t *, uint64_t *, NmA740Ubwc4Layout *) {
    return NM_EMIT_ERR_INVALID_ARGUMENT;
}
"""
program += extract("struct NmA740GmemClipRect {", "\n};",
                   (pm4/"include/pm4_a740/ib_writer.hpp").read_text()) + "\n};\n"
program += extract("bool gmem_tile_hits_clip(", "\n}") + "\n}\n"
program += r"""
#include "opd_tile_clip.hpp"
int main() {
    NmRenderPassBeginPayload rp{};
    rp.sample_count=1; rp.render_width=1152; rp.render_height=768;
    rp.render_mode=NM_RENDER_MODE_GMEM;
    rp.color_count=1;
    auto &color=rp.colors[0];
    color.pixel_format=NM_FMT_BGRA8_UNORM;
    color.layout=NM_LAYOUT_TILED_6_3;
    color.load_action=NM_LOAD_ACTION_LOAD;
    color.store_action=NM_STORE_ACTION_STORE;
    auto &ds=rp.depth_stencil;
    ds=color; ds.pixel_format=NM_FMT_DEPTH32_FLOAT;
    NmRenderPassAttachmentDesc stencil=ds;
    stencil.pixel_format=NM_FMT_STENCIL8;
    const NmRenderPassAttachmentDesc *sep_stencil_ptr=&stencil;
    NmA740GmemTilePlan plan{};
    plan.bin_w=576; plan.bin_h=384;
    plan.tile_count_x=plan.tile_count_y=2;
    plan.total_tiles=4;
    plan.resolve_w_aligned=rp.render_width;
    plan.resolve_h_aligned=rp.render_height;
    NmViewportScissorPayload vp{};
    vp.scissor_x=33; vp.scissor_y=17; vp.scissor_w=80; vp.scissor_h=40;
    const auto *batch_bytes=reinterpret_cast<const uint8_t*>(&vp);
    NmCommandBatchHeader hdr{};
    NmCommandRecord commands[4]{};
    commands[1].opcode=NM_CMD_SET_VIEWPORT_SCISSOR; commands[1].payload_bytes=sizeof(vp);
    commands[2].opcode=NM_CMD_DRAW_PRIMITIVES;
    const std::pair<unsigned,unsigned> fused_spans[]={{0,3}};
    auto pass_body_unsafe_for_multitile_gmem=[](unsigned,unsigned){return false;};
    unsigned resolve_mask=0;
    nm::pm4::OpdTileClip localClip;
"""
program += extract("struct GmemScissorClip {", "const GmemScissorClip scissor_clip =")
program += r"""
    auto expect=[&](bool clipped){
        auto c=compute_gmem_scissor_clip();
        assert(c.active==clipped);
        if (clipped) assert(c.tiles==1 && c.rect.x0==32 && c.rect.x1==128 &&
                            c.rect.y0==16 && c.rect.y1==60);
    };
    expect(true); // ordinary color-only compositor pass
    rp.has_depth_stencil=1;
    expect(true); // depth-only LOAD
    auto actions=[&](unsigned load,unsigned store,unsigned extra) {
        ds.flags=extra | NM_ATT_FLAG_HAS_STENCIL_ACTIONS |
            (load<<NM_ATT_FLAG_STENCIL_LOAD_SHIFT) | (store<<NM_ATT_FLAG_STENCIL_STORE_SHIFT);
        stencil.load_action=load; stencil.store_action=store;
    };
    const unsigned separate=NM_ATT_FLAG_HAS_SEPARATE_STENCIL;
    actions(NM_LOAD_ACTION_CLEAR,NM_STORE_ACTION_STORE,separate);
    expect(false); // all four tiles must store the clear, including three undrawn tiles
    actions(NM_LOAD_ACTION_CLEAR,NM_STORE_ACTION_DONT_CARE,separate);
    expect(true);
    actions(NM_LOAD_ACTION_LOAD,NM_STORE_ACTION_STORE,separate);
    expect(true);
    sep_stencil_ptr=nullptr;
    expect(false);
    sep_stencil_ptr=&stencil;
    stencil.layout=NM_LAYOUT_UBWC_4;
    expect(false);
    sep_stencil_ptr=nullptr;
    for (auto format : {NM_FMT_DEPTH32_FLOAT_STENCIL8,NM_FMT_STENCIL8}) {
        ds.pixel_format=format;
        actions(NM_LOAD_ACTION_CLEAR,NM_STORE_ACTION_STORE,0);
        expect(false);
        actions(NM_LOAD_ACTION_LOAD,NM_STORE_ACTION_STORE,0);
        expect(true);
    }
    puts("PASS 028 GMEM standalone S8 clear covers all 4 tiles; LOAD and discard retain clipping");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/"stencil"
    subprocess.run(["xcrun","--sdk","macosx","clang++","-std=c++20","-O1","-Wall","-Wextra",
                    "-Werror","-DOPD_RUNTIME_017=1","-fsanitize=address,undefined",
                    "-fno-sanitize-recover=all","-I",pm4/"include","-I",pm4/"src",
                    "-I",native/"schema/include","-x","c++","-","-o",exe],
                   input=program,text=True,check=True)
    subprocess.run([exe],check=True)
if len(sys.argv)==2:
    stage = Path(sys.argv[1])/"work/metal"
    obj = (stage/"obj/pm4/emitter.o").read_bytes()
    assert obj and obj in (stage/"out/libpm4_a740.a").read_bytes()
    print("PASS 028 staged PM4 archive contains its emitter object")
