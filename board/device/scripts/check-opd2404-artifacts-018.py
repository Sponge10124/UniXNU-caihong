#!/usr/bin/env python3
"""Exercise the real first-attachment branch and decode Adreno GMEM PM4 offline."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Run with assertions enabled and optionally a build directory")
metal = Path(__file__).resolve().parents[3] / "metal/NativeMetal-fuxi"
pm4 = metal / "cpp/pm4-a740"
source = (metal / "objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm").read_text()

def fragment(a, b):
    assert source.count(a) == 1, a
    start = source.index(a)
    return source[start:source.index(b, start)].replace("__unsafe_unretained ", "").replace(
        "->_desc.", "->_desc->")

assert source.count("opdArmOffscreen018(tex)") == 3
assert "!hasExplicit && !isDepthStencil && opdArmOffscreen018(tex)" in source
code = r"""
#include "pm4_a740/ib_writer.hpp"
#include "pm4_a740/ubwc_a740.h"
#include <cassert>
#include <cstdio>
using namespace nm::pm4;
#define os_log(...) ((void)0)
enum {MTLTextureUsageRenderTarget=4,MTLTextureUsageShaderRead=1,MTLTextureUsageShaderWrite=2,
      MTLStorageModePrivate=2,MTLTextureType2D=2};
constexpr bool NO=false;
static bool nm_v2_is_cai_backboard(){return true;}
struct Desc {
    unsigned usage=5, storageMode=2, width=512,height=512,textureType=2,
        sampleCount=1, arrayLength=1, mipmapLevelCount=1;
};
struct NMV2Texture {
    Desc *_desc;
    NMV2Texture *_parentTexture=nullptr;
    bool _needsGpuClearOnFirstUse=false,_framebufferOnly=false,_iosurface=false,
        _iosurfaceRoot=false,_iosurfaceShadowRoot=false,_parentBuffer=false;
    unsigned _layout=NM_LAYOUT_TILED_6_3,_nmPixelFormat=NM_FMT_BGRA8_UNORM,
         _gpuRotMode=0,_baseMipLevel=0,_baseArrayLayer=0,_bufferOffset=0,_bytesPerRow=2048;
    struct {uint64_t gpu_va=0x100000000;} _res{};
};
"""
code += fragment("static inline bool opdArmOffscreen018(", "\n#endif")
code += fragment("static inline NMV2Texture *opdClearOwner017(", "// Reverse captures")
code += r"""
static void submit(NMV2Texture *target, NmRenderPassBeginPayload &rp,bool begin) {
    NMV2Texture *colorTextures[8]={target};
"""
code += fragment("// GPU fast-clear newly-popped pooled >4 MiB","// Portrait GPU-rotated IOSurface coherence:")
code += "    if (begin) {\n"
code += fragment("// Keep the first-use clear armed","// Only the current command buffer can use")
code += r"""
    }
}
static unsigned replay(const NmRenderPassBeginPayload &rp,unsigned before) {
    NmA740GmemTilePlan plan{};
    assert(nm_a740_plan_gmem_tiles_mrt_for_chip(NM_ADRENO750_CHIP_ID,&rp,nullptr,0,&plan)==NM_EMIT_OK);
    IbWriter w;
    for(unsigned y=0;y<plan.tile_count_y;++y) for(unsigned x=0;x<plan.tile_count_x;++x) {
        w.reset_scratch(NM_ADRENO750_CHIP_ID,32768);
        assert(w.ensure_budget(2048,0,0,NM_IB_SEG_CONTAINS_RENDER_PASS)==NM_EMIT_OK);
        assert(w.begin_pass(1,true)==NM_EMIT_OK);
        assert(emit_gmem_tile_begin(w,rp,plan,x,y)==NM_EMIT_OK);
        assert(emit_gmem_tile_end_mrt(w,rp,plan,nullptr,0)==NM_EMIT_OK);
        const auto &v=w.scratch_words();
        unsigned clears=0,loads=0,stores=0,fill=0xdeadbeef,edge=0xff000000;
        unsigned op=UINT32_MAX,tl=UINT32_MAX,br=UINT32_MAX,offset=UINT32_MAX;
        for(size_t i=0;i<v.size();) {
            const unsigned p=v[i++],kind=p>>28,n=p&(kind==4?127:32767);
            assert((kind==4||kind==7)&&i+n<=v.size());
            if(kind==4) for(unsigned j=0;j<n;++j) {
                unsigned reg=((p>>8)&0x3ffff)+j,word=v[i+j];
                if(reg==REG_A6XX_RB_RESOLVE_CLEAR_COLOR_DW0) fill=word;
                if(reg==REG_A6XX_RB_RESOLVE_CNTL_1) tl=word;
                if(reg==REG_A6XX_RB_RESOLVE_CNTL_2) br=word;
                if(reg==REG_A6XX_RB_RESOLVE_WINDOW_OFFSET) offset=word;
                if(reg==REG_A6XX_RB_RESOLVE_OPERATION) {
                    op=(word&A6XX_RB_RESOLVE_OPERATION_TYPE__MASK)>>A6XX_RB_RESOLVE_OPERATION_TYPE__SHIFT;
                }
            }
            if(kind==7 && ((p>>16)&127)==CP_CONTEXT_REG_BUNCH) {
                assert(!(n&1u));
                for(unsigned j=0;j<n;j+=2)
                    if(v[i+j]==REG_A6XX_RB_RESOLVE_WINDOW_OFFSET) offset=v[i+j+1];
            }
            if(kind==7 && ((p>>16)&127)==CP_EVENT_WRITE7 && n &&
               (v[i]&CP_EVENT_WRITE7_0_EVENT__MASK)==CCU_RESOLVE) {
                assert(offset==(x*plan.bin_w | ((y*plan.bin_h)<<16)));
                const bool exact = op==BLIT_EVENT_CLEAR;
                const unsigned width = exact ? rp.render_width : plan.resolve_w_aligned;
                const unsigned height = exact ? rp.render_height : plan.resolve_h_aligned;
                assert(tl==0 && (br&0xffff)==width-1 && (br>>16)==height-1);
                if(op==BLIT_EVENT_CLEAR) {++clears;edge=fill;}
                if(op==BLIT_EVENT_LOAD) {++loads;edge=before;}
                if(op==BLIT_EVENT_STORE) ++stores;
            }
            i+=n;
        }
        // An unpainted edge pixel inherits the tile initialization operation.
        auto a=rp.colors[0].load_action;
        assert(clears==(a==NM_LOAD_ACTION_CLEAR)&&loads==(a==NM_LOAD_ACTION_LOAD)&&stores==1);
        if(a==NM_LOAD_ACTION_CLEAR) assert(edge==(rp.colors[0].clear_value[3]?0xff0000ffu:0u));
        if(a==NM_LOAD_ACTION_LOAD) assert(edge==before);
        if(a==NM_LOAD_ACTION_DONT_CARE) assert(edge==0xff000000u);
    }
    return plan.total_tiles;
}
int main() {
    Desc d;
    NMV2Texture t{&d};
    assert(opdArmOffscreen018(&t));
    for(unsigned *p:{&d.usage,&d.storageMode,&d.textureType,&d.arrayLength,&d.mipmapLevelCount,&d.sampleCount,&t._nmPixelFormat}) {
        auto keep=*p;*p=0;assert(!opdArmOffscreen018(&t));*p=keep;
    }
    d.usage=7;assert(!opdArmOffscreen018(&t));d.usage=5;
    for (unsigned width:{1536u,3000u,2120u,636u})
    for(unsigned layout:{NM_LAYOUT_LINEAR,NM_LAYOUT_TILED_6_3}) {
        t._layout=layout;
        NmRenderPassBeginPayload rp{};
        rp.render_mode=NM_RENDER_MODE_GMEM;
        rp.color_count=rp.sample_count=1;
        auto &c=rp.colors[0];
        c.va=t._res.gpu_va;c.layout=layout;c.pixel_format=t._nmPixelFormat;
        c.width=rp.render_width=d.width=width;
        c.height=rp.render_height=d.height=width==3000?2120:(width==2120?3000:(width==636?900:1024));
        if(layout==NM_LAYOUT_TILED_6_3) {
            NmA740Tiled63Layout tiled{};
            assert(nm_a740_compute_tiled63_layout(c.width,c.height,c.pixel_format,1,1,&tiled)==NM_EMIT_OK);
            c.stride_bytes=t._bytesPerRow=tiled.pixel_pitch;
            c.size_bytes=tiled.total_bo_bytes;
            c.array_pitch_bytes=tiled.layer_size;
        } else {
            c.stride_bytes=t._bytesPerRow=((c.width+63)&~63u)*4;
            c.size_bytes=c.array_pitch_bytes=c.height*c.stride_bytes;
        }
        c.store_action=NM_STORE_ACTION_STORE;
        NMV2Texture view=t,sibling=t;view._parentTexture=&t;sibling._parentTexture=&view;
        for(unsigned a:{NM_LOAD_ACTION_DONT_CARE,NM_LOAD_ACTION_LOAD,NM_LOAD_ACTION_CLEAR}) {
            c.load_action=a;c.clear_value[0]=c.clear_value[3]=0x3f800000;
            assert(replay(rp,0x7f123456)>(width==636?0u:1u));
            t._needsGpuClearOnFirstUse=opdArmOffscreen018(&t);
            submit(&sibling,rp,false);
            assert(t._needsGpuClearOnFirstUse);
            c.load_action=a;c.clear_value[0]=c.clear_value[3]=0x3f800000;
            submit(&view,rp,true);
            assert(!t._needsGpuClearOnFirstUse);
            assert(c.load_action==(a==NM_LOAD_ACTION_LOAD?a:NM_LOAD_ACTION_CLEAR));
            if(a==NM_LOAD_ACTION_DONT_CARE) for(auto value:c.clear_value) assert(!value);
            replay(rp,0x7f123456);
            c.load_action=NM_LOAD_ACTION_LOAD;submit(&sibling,rp,true);
            assert(c.load_action==NM_LOAD_ACTION_LOAD);replay(rp,0xfe713a01);
            c.load_action=NM_LOAD_ACTION_DONT_CARE;submit(&t,rp,true);
            assert(c.load_action==NM_LOAD_ACTION_DONT_CARE);
        }
        // Reallocation can reuse the same GPU VA. A new owner must not
        // inherit the previous owner's completed first-use state.
        auto fresh=t;
        fresh._needsGpuClearOnFirstUse=opdArmOffscreen018(&fresh);
        submit(&fresh,rp,true);
        assert(c.load_action==NM_LOAD_ACTION_CLEAR && !fresh._needsGpuClearOnFirstUse);
        replay(rp,0xff010203);
        c.load_action=NM_LOAD_ACTION_DONT_CARE;
        for(bool *p:{&t._iosurface,&t._iosurfaceRoot,&t._iosurfaceShadowRoot,&view._iosurfaceRoot}) {
            *p=true;t._needsGpuClearOnFirstUse=true;submit(&view,rp,true);
            assert(c.load_action==NM_LOAD_ACTION_DONT_CARE);*p=false;
        }
    }
    puts("PASS 018 compositor initialization, aliased views, PM4 multi-tile clear/load/store, transparent and retained edges");
}
"""
with tempfile.TemporaryDirectory() as td:
    exe = Path(td) / "artifacts"
    subprocess.run(["xcrun","--sdk","macosx","clang++","-std=c++20","-DOPD_RUNTIME_017=1",
                    "-DOPD_RUNTIME_018=1","-fsanitize=address,undefined","-fno-sanitize-recover=all",
                    "-I",metal/"schema/include","-I",pm4/"include","-I",pm4/"third_party/mesa-registers/generated",
                    *(pm4/"src"/f for f in ["ib_writer.cpp","gmem_a740.cpp","sysmem_3d.cpp","ubwc_a740.cpp"]),
                    "-x","c++","-","-o",exe],text=True,input=code,check=True)
    subprocess.run([exe],check=True)
if len(sys.argv)==2:
    bundle=Path(sys.argv[1])/"work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal"
    assert b"nm-opd-init018: clear=" in bundle.read_bytes()
    print("PASS 018 first-attachment diagnostic is in the built Metal bundle")
