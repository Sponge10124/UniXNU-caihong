#!/usr/bin/env python3
"""Replay 035 and 036 A750 batches and inspect emitted PM4, not source strings."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("usage: check-opd2404-render-036.py [build-dir]")
root = Path(__file__).resolve().parents[3]
metal = root / "metal/NativeMetal-fuxi"
pm4 = metal / "cpp/pm4-a740"
src = pm4 / "src"
fixture = (pm4 / "tests/pm4_a740_test.cpp").read_text()
# Reuse the upstream resource, ABI, relocation, scissor, draw and packet helpers.
program = fixture[:fixture.index("void test_standalone_scanout()")]
start = fixture.index("void test_gmem_scissor_union_clip_and_tile_culling()")
body = fixture[start:fixture.index("    auto run = ", start)]
body = body.replace("rp_out = rp;", """
        // The stale values are ignored for DONT_CARE. Never convert them to a color.
        rp.colors[0].clear_value[3] = 0x3f800000u;
        rp_out = rp;""").replace("NM_FMT_DEPTH32_FLOAT", "NM_FMT_STENCIL8")
program += """
#if OPD_RUNTIME_036
extern "C" uint64_t opd_late_color_clears036();
#endif
""" + body + r"""
    unsigned runs = 0;
    for (auto layout : {NM_LAYOUT_LINEAR, NM_LAYOUT_TILED_6_3, NM_LAYOUT_UBWC_4}) {
        for (auto load : {NM_LOAD_ACTION_DONT_CARE, NM_LOAD_ACTION_CLEAR, NM_LOAD_ACTION_LOAD}) {
            for (bool keep : {false, true}) {
                Cfg c{};
                c.w = 1024; c.h = 768; c.load = load; c.layout = layout;
                c.steps = {{Step::Scissor, 32, 32, 128, 64}, {Step::Draw}};
                c.transient_depth_clear = keep;
                NmRenderPassBeginPayload rp{};
                auto bytes = build(c, rp);
                const auto original = bytes;
                auto lim = desk_a750;
                lim.prefer_gmem_1x = keep;
                nm::pm4::SegmentedBatch b;
#if OPD_RUNTIME_036
                const auto before = opd_late_color_clears036();
#endif
                auto st = nm::pm4::emit_command_batch(bytes.data(),bytes.size(),as_gen,lim,b);
                assert(st == NM_EMIT_OK && bytes == original);
                auto s = scan(b);
                unsigned color = 0, stencil = 0;
                for (const auto &op : s.ops) {
                    if (op.type != BLIT_EVENT_CLEAR) continue;
                    if (op.buffer_id == 9) { ++stencil; continue; }
                    if (op.buffer_id) continue;
                    ++color;
                    assert(!op.x0 && !op.y0 && op.x2 == c.w-1 && op.y2 == c.h-1);
                }
                assert((s.tiles > 0) == keep);
                assert((stencil > 0) == keep);
                const bool zero = load == NM_LOAD_ACTION_DONT_CARE && (keep || OPD_RUNTIME_036);
                if (!keep) {
                    assert(color == unsigned(zero || load == NM_LOAD_ACTION_CLEAR));
                    uint32_t value = 0;
                    bool found = last_reg_value(b.words, REG_A6XX_RB_RESOLVE_CLEAR_COLOR_DW0, &value);
                    if (zero) assert(found && value == 0u);
                    if (load == NM_LOAD_ACTION_CLEAR) assert(found && value != 0u);
                } else {
                    assert(color == (load == NM_LOAD_ACTION_LOAD ? 0u : s.tiles));
                }
#if OPD_RUNTIME_036
                assert(opd_late_color_clears036() == before + unsigned(!keep && zero));
#endif
                ++runs;
            }
        }
    }
    printf("PASS %d A750 replay %u cases incl GMEM/S8 and final SYSMEM\n",
           35 + OPD_RUNTIME_036, runs);
}
} // namespace
int main() { test_gmem_scissor_union_clip_and_tile_culling(); }
"""
mm = (metal / "objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm").read_text()
emitter = (src / "emitter.cpp").read_text()
# Run the implementation unchanged except for Objective-C property syntax.
# The retire/re-describe and CPU publication service are represented by stubs.
helpers = mm[mm.index("static std::atomic<uint64_t> opdRtTries036"):]
helpers = helpers[:helpers.index("\n#endif")].replace("desc.", "desc->")
demote = emitter[emitter.index("static unsigned opdDemotedColor036("):]
demote = demote[:demote.index("\n#endif")]
guards = r"""
#include <atomic>
#include <cassert>
#include <cstring>
#include <cstdio>
#include <vector>
#include "native_metal/command_batch.h"
using NmV2RenderPipelineMrtExt = NmRenderPipelineMrtExtPayload;
constexpr int NM_V2_OK=0, MTLStorageModePrivate=2, MTLTextureType2D=2;
struct MTLTextureDescriptor { int storageMode=2,textureType=2; };
static const char *proc;
#define getprogname() proc
bool nm_v2_is_depth_stencil_format(unsigned fmt) { return fmt==NM_FMT_STENCIL8; }
struct NmV2Device {};
struct NmV2ResourceInfo {
    uint64_t token_id, token_generation, token_kind, token_flags;
    void *cpu_ptr;
    uint64_t size_bytes;
};
unsigned destroyed=0,marks=0;
uint64_t lastLen=0;
bool fail=false;
int nm_v2_resource_mark_cpu_written_range(NmV2Device *,uint64_t id,uint64_t gen,uint64_t kind,
        uint64_t flags,uint64_t start,uint64_t len) {
    assert(id==4 && gen==3 && kind==2 && flags==1 && !start);
    ++marks; lastLen=len;
    return fail ? -1 : 0;
}
int nm_v2_resource_destroy(NmV2Device *,uint64_t id,uint64_t gen,uint64_t kind,uint64_t flags) {
    assert(id==4 && gen==3 && kind==2 && flags==1);
    ++destroyed; return 0;
}
""" + helpers + "\n" + demote + r"""
int main(int argc,char **argv) {
    assert(argc==2);
    proc=argv[1];
    MTLTextureDescriptor d{};
    auto applies=[&](bool eligible=true,bool priv=true,unsigned fmt=NM_FMT_BGRA8_UNORM,unsigned samples=1) {
        return opdMappedRt036(eligible,priv,&d,fmt,samples);
    };
    if (!strcmp(proc,"app")) { assert(!applies()); return 0; }
    assert(applies() && !applies(false) && !applies(true,false));
    assert(!applies(true,true,NM_FMT_STENCIL8) && !applies(true,true,NM_FMT_BGRA8_UNORM,4));
    d.storageMode=3; assert(!applies());
    d.storageMode=2; d.textureType=7; assert(!applies());
    NmV2RenderPipelineMrtExt mrt{};
    mrt.mrt_count=1; mrt.mrts[0].pixel_format=NM_FMT_BGRA8_UNORM;
    auto omit=[&](unsigned channels,bool panel=true,unsigned rot=1u,unsigned writes=0u,bool valid=true) {
        mrt.mrts[0].color_write_mask=channels;
        return opdNoPanelColor036(panel,rot,writes,mrt,valid);
    };
    assert(omit(0) && !omit(0,false) && !omit(0,true,2) && !omit(0,true,1,1));
    assert(!omit(0,true,1,0,false));
    for (unsigned c=1; c<=15; ++c) assert(!omit(c));
    // A full stencil-only rectangle followed by a 64-row color rectangle.
    unsigned top=3000,bottom=0;
    auto damage=[&](unsigned c,unsigned y0,unsigned y1) {
        if (!omit(c)) { top=std::min(top,y0); bottom=std::max(bottom,y1); }
    };
    damage(0,0,3000); damage(15,256,320); damage(0,0,3000);
    assert(top==256 && bottom==320);
    mrt.mrt_count=2; assert(!omit(0));
    mrt.mrt_count=1; mrt.mrts[0].pixel_format=NM_FMT_NONE; assert(!omit(0));
    constexpr size_t bytes=12032u * 2120u;
    std::vector<uint8_t> bo(bytes+4096, 0x5a);
    NmV2Device dev{};
    for (unsigned i=0; i<7; ++i) {
        const bool found=i!=0;
        NmV2ResourceInfo o=found ? NmV2ResourceInfo{4,3,2,1,bo.data(),bo.size()} : NmV2ResourceInfo{};
        uint64_t epoch=found ? 4 : 0;
        if (i==1) o.cpu_ptr=nullptr;
        if (i==2) o.size_bytes=bytes-1;
        if (i==3) epoch=0;
        fail=i==5;
        unsigned old=destroyed;
        bool ok=opdTakeRt036(&dev,found,i==4 ? 0 : bytes,o,epoch);
        assert(ok==(i==6));
        assert(destroyed==old+unsigned(!ok && found));
        if (!ok) assert(!o.cpu_ptr && !o.token_id && !epoch);
        if (i<5) assert(!marks && bo.front()==0x5a && bo[bytes-1]==0x5a);
        if (i>=5) assert(lastLen==bytes && !bo.front() && !bo[bytes-1]);
        assert(bo[bytes]==0x5a && bo.back()==0x5a);
        if (ok) assert(o.token_id==4 && epoch==4 && marks==2);
        if (fail) memset(bo.data(), 0x5a, bytes);
    }
    assert(opdRtTries036==7 && opdRtRejects036==5 && opdRtHits036==1 && opdRtBytes036==bytes);
    NmRenderPassBeginPayload a{};
    a.color_count=8; a.sample_count=1; a.render_mode=NM_RENDER_MODE_SYSMEM;
    for (auto &c : a.colors) {
        c.pixel_format=NM_FMT_BGRA8_UNORM; c.va=4096;
        c.load_action=NM_LOAD_ACTION_DONT_CARE; c.store_action=NM_STORE_ACTION_STORE;
        c.clear_value[0]=~0u;
    }
    a.colors[0].load_action=NM_LOAD_ACTION_LOAD;
    a.colors[1].load_action=NM_LOAD_ACTION_CLEAR;
    a.colors[2].store_action=NM_STORE_ACTION_DONT_CARE;
    a.colors[3].flags=NM_ATT_FLAG_HAS_RESOLVE_TARGET;
    a.colors[4].va=0;
    a.colors[5].pixel_format=NM_FMT_NONE;
    a.has_depth_stencil=1;
    a.depth_stencil=a.colors[7]; a.depth_stencil.pixel_format=NM_FMT_STENCIL8;
    const auto before=a;
    for(unsigned i=0; i<4; ++i) {
        auto skip=a;
        if(i==0) skip.reserved=2;
        if(i==1) skip.sample_count=4;
        if(i==2) skip.render_mode=NM_RENDER_MODE_GMEM;
        if(i==3) skip.color_count=9;
        assert(!opdDemotedColor036(skip,0));
    }
    assert(opdDemotedColor036(a,1u<<6)==1);
    assert(!memcmp(a.colors,before.colors,sizeof(a.colors[0])*7));
    assert(!memcmp(&a.depth_stencil,&before.depth_stencil,sizeof(a.depth_stencil)));
    assert(a.colors[7].load_action==NM_LOAD_ACTION_CLEAR && !a.colors[7].clear_value[0]);
    assert(!opdDemotedColor036(a,1u<<6));
    printf("PASS 036 %s pool hit, 5 rejected resources released once, miss and MRT/load/resolve and color-mask guards\n",proc);
}
"""
flags = ["xcrun", "--sdk", "macosx", "clang++", "-std=c++20", "-O0",
         "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-Wno-unused-parameter",
         "-I", metal/"schema/include", "-I", pm4/"include", "-I", src,
         "-isystem", pm4/"third_party/mesa-registers/generated",
         *[f"-DOPD_RUNTIME_{i:03d}=1" for i in (17,18,19,27,28,29,30,31,32,33,34,35)]]
with tempfile.TemporaryDirectory(prefix="render036-") as tmp:
    wd = Path(tmp)
    test = wd/"render.cpp"
    test.write_text(program)
    def compile_unit(args):
        unit, variant = args
        obj = wd/f"{unit.stem}-{variant}.o"
        sp.run([*flags, f"-DOPD_RUNTIME_036={variant}", "-c",unit,"-o",obj],check=True)
        return obj
    shared = [src/f"{name}.cpp" for name in
              ("ib_writer", "descriptors_a740", "sysmem_3d", "ubwc_a740", "gmem_a740")]
    helper = wd/"guards"
    sp.run([*flags,"-DOPD_RUNTIME_036=1","-x","c++","-","-o",helper],
           input=guards,text=True,check=True)
    for name in ("backboardd","SpringBoard","app"):
        sp.run([helper,name],check=True)
    with ThreadPoolExecutor(max_workers=4) as pool:
        units = [(x,0) for x in shared]+[(x,v) for v in (0,1) for x in (src/"emitter.cpp",test)]
        objects = dict(zip(units, pool.map(compile_unit, units)))
    env = {k:v for k,v in os.environ.items() if not k.startswith("NATIVE_METAL_")}
    for v in (0,1):
        exe = wd/f"check-{v}"
        sp.run([*flags[:4], "-fsanitize=address,undefined", *[objects[x,0] for x in shared],
                objects[src/"emitter.cpp",v],objects[test,v],"-o",exe],check=True)
        sp.run([exe],env=env,check=True)
if len(sys.argv) == 2:
    stage = Path(sys.argv[1])/"work/metal"
    obj = (stage/"obj/pm4/emitter.o").read_bytes()
    assert b"opd_late_color_clears036" in obj and obj in (stage/"out/libpm4_a740.a").read_bytes()
    assert b"nm-opd-render36" in (stage/"out/Plugin.o").read_bytes()
    print("PASS 036 staged PM4 archive contains its 036 emitter")
