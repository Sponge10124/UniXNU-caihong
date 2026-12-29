#!/usr/bin/env python3
"""Replay actual first-frame decisions and check GPU tile packets offline."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Run with assertions enabled and optionally a build directory")
metal = Path(__file__).resolve().parents[3] / "metal/NativeMetal-fuxi"
pm4 = metal / "cpp/pm4-a740"
objc = metal / "objc/NativeAdrenoMetalV2"
src = (objc / "NativeAdrenoMetalV2.mm").read_text()


def part(start, stop, source=src):
    assert source.count(start) == 1, start
    i = source.index(start)
    return source[i:source.index(stop, i)].replace("__unsafe_unretained ", "").replace("->_desc.", "->_desc->")


assert src.count("opdArmFrame020(tex)") == 3
assert "_desc.type == MTLHeapTypeAutomatic && opdArmFrame020(tex)" in src
assert src.count("root->_opdFirstRot020 = firstRot020") == 1
assert "tex->_opdFirstFrame020 = !borrowedCached && firstRot020" in src
assert src.index("opdFrames[i].prepare(") < src.index("GPU A2D reverse rotation load failed") < \
       src.index("// Keep the first-use clear armed") < src.index("opdFrames[i].started(")
code = r"""
#include "pm4_a740/ib_writer.hpp"
#include "pm4_a740/ubwc_a740.h"
#include "OpdCompose019.h"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstdlib>
using namespace nm::pm4;
#define os_log(...) ((void)0)
#define nil nullptr
static bool nm_v2_is_cai_backboard() {return true;}
enum { MTLTextureUsageUnknown=0, MTLTextureUsageShaderRead=1, MTLTextureUsageShaderWrite=2,
       MTLTextureUsageRenderTarget=4, MTLStorageModePrivate=2, MTLTextureType2D=2 };
struct Desc {
    unsigned width=2120, height=3000, sampleCount=1, mipmapLevelCount=1, arrayLength=1,
        storageMode=MTLStorageModePrivate, textureType=MTLTextureType2D, usage=5;
};
struct Root { bool _opdFirstRot020=false; };
struct NMV2Texture {
    Desc *_desc;
    NMV2Texture *_parentTexture=nullptr;
    Root *_iosurfaceRoot=nullptr;
    bool _framebufferOnly=false, _aliasable=false, _iosurface=false, _iosurfaceShadowRoot=false,
         _parentBuffer=false, _isBufferShadow=false, _borrowedGpuRotRes=false, _gpuRotLogicalInit=false,
         _opdFirstFrame020=false, _needsGpuClearOnFirstUse=false, _opdPrivatePreview=false, _heap=false;
    unsigned _layout=NM_LAYOUT_LINEAR, _nmPixelFormat=NM_FMT_BGRA8_UNORM,
         _baseMipLevel=0, _baseArrayLayer=0, _bufferOffset=0, _bytesPerRow=8704,
         _iosurfacePlane=0, _gpuRotMode=0, _gpuRotPhysW=0, _gpuRotPhysH=0, _gpuRotPhysBpr=0;
    struct Res{uint64_t gpu_va=0x100000000,token_id=0;} _res{},_gpuRotPhysView{};
};
"""
code += part("static inline NMV2Texture *nm_v2_texture_gpu_rot_root(", "static inline NMV2Texture *nm_v2_texture_sample_gpu_rot_root(")
code += part("static inline NMV2Texture *opdClearOwner017(", "// Reverse captures")
code += part("static inline bool opdPanelFrame020(", "\n#endif")
code += r"""
static bool arm(const Desc& desc,unsigned bpr,unsigned plane=0,unsigned p0RotMode=3) {
    const unsigned planeCount=1, p0Bpp=4, fmt=NM_FMT_BGRA8_UNORM, planeWidth=desc.height;
    const bool rawDescFbOnly=true;
"""
code += part("const bool firstRot020 =", "\n#endif")
code += r"""
    return firstRot020;
}
static void encode(NMV2Texture *t, NmRenderPassBeginPayload &rp,bool ok=true,bool resolveMask=false) {
    NMV2Texture *colorTextures[8]={t}, *opdClearOwners[8]={opdClearOwner017(t)};
    unsigned derivedWidth=rp.render_width, derivedHeight=rp.render_height,
        activeColorCount=rp.color_count, passSampleCount=rp.sample_count, renderArrayLen=1;
    bool ssResolveCount=false, hasSepStencil=false, hasVisDesc=false;
"""
code += part("OpdFrame020 opdFrames[8]{};", "        if (!rotRoot) continue;").replace("#endif", "", 1)
code += r"""
    }
    if (ok) for (int i=0;i<8;++i) {
"""
code += part("if (colorTextures[i]) opdFrames[i].started(", "\n#endif")
code += r"""
    }
}
"""
# Reuse the 018 PM4 decoder, including the clear/load/store checks for every tile.
old = Path(__file__).with_name("check-opd2404-artifacts-018.py").read_text()
code += part("static unsigned replay(", "int main()", old)
code += r"""
int main(){
    for (unsigned w:{2120u,3000u,636u,900u}) {
        Desc d{w, w==2120?3000u:w==3000?2120u:w==636?900u:636u};
        NMV2Texture t{&d};
        NmRenderPassBeginPayload rp{};
        rp.render_mode=NM_RENDER_MODE_GMEM;
        rp.color_count=rp.sample_count=1;
        auto &c=rp.colors[0];
        c.va=t._res.gpu_va; c.layout=t._layout; c.pixel_format=t._nmPixelFormat;
        c.width=rp.render_width=d.width; c.height=rp.render_height=d.height;
        c.stride_bytes=t._bytesPerRow=((c.width+63)&~63u)*4;
        c.size_bytes=c.array_pitch_bytes=c.height*c.stride_bytes;
        c.store_action=NM_STORE_ACTION_STORE;
        d.usage=7; assert(!opdArmFrame020(&t));
        d.usage=0; assert(opdArmFrame020(&t));
        d.usage=4; assert(opdArmFrame020(&t));
        t._framebufferOnly=true; assert(!opdArmFrame020(&t)); t._framebufferOnly=false;
        Root root;
        for (unsigned kind=0;kind<4;++kind) {
            auto a=t;
            const bool rot=kind>=2;
            if(rot&&!opdPanelFrame020(w,d.height)) continue;
            d.usage=rot?5:4;
            a._heap=kind==1;
            if(rot) {
                a._framebufferOnly=a._iosurface=true;
                a._iosurfaceRoot=&root;
                a._gpuRotMode=3;
                a._gpuRotPhysView={0x200000000,42};
                a._gpuRotPhysW=d.height; a._gpuRotPhysH=w;
                a._gpuRotPhysBpr=w==2120?12032:8704;
                a._borrowedGpuRotRes=kind==2;
                assert(arm(d,a._gpuRotPhysBpr) && !arm(d,a._gpuRotPhysBpr+64));
                assert(!arm(d,a._gpuRotPhysBpr,1) && !arm(d,a._gpuRotPhysBpr,0,2));
            }
            auto view=a, sibling=a;
            view._parentTexture=&a; view._gpuRotMode=0; view._gpuRotPhysView.token_id=0;
            if (kind!=2) sibling=view;
            auto &pending=kind==2?root._opdFirstRot020:a._opdFirstFrame020;
            for (unsigned load:{NM_LOAD_ACTION_DONT_CARE,NM_LOAD_ACTION_LOAD,NM_LOAD_ACTION_CLEAR}) {
                pending=rot?arm(d,a._gpuRotPhysBpr):opdArmFrame020(&a);
                assert(pending);
                c.store_action=NM_STORE_ACTION_DONT_CARE; c.load_action=NM_LOAD_ACTION_DONT_CARE;
                encode(&view,rp); assert(pending && c.load_action==NM_LOAD_ACTION_DONT_CARE);
                c.store_action=NM_STORE_ACTION_STORE;
                c.load_action=load; encode(&view,rp,false); assert(pending);
                c.load_action=load; c.clear_value[0]=c.clear_value[3]=0x3f800000;
                encode(&sibling,rp); assert(!pending);
                assert(c.load_action==(load==NM_LOAD_ACTION_LOAD?load:NM_LOAD_ACTION_CLEAR));
                if (load==NM_LOAD_ACTION_DONT_CARE) for(auto v:c.clear_value) assert(v==0);
                else assert(c.clear_value[3]==0x3f800000);
                assert(replay(rp,0x7f112233)>0);
                c.load_action=NM_LOAD_ACTION_DONT_CARE;
                encode(&view,rp); assert(c.load_action==NM_LOAD_ACTION_DONT_CARE);
            }
            for(int i=0;i<13;++i) {
                auto bad=view;
                auto b=rp;
                switch(i) {
                    case 0: bad._res.gpu_va+=64;break;
                    case 1: bad._baseMipLevel=1;break;
                    case 2: bad._aliasable=true;break;
                    case 3: bad._iosurfaceShadowRoot=true;break;
                    case 4: bad._bufferOffset=64;break;
                    case 5: bad._parentBuffer=true;break;
                    case 6: bad._bytesPerRow+=64;break;
                    case 7: --b.render_width;break;
                    case 8: b.sample_count=4;break;
                    case 9: b.render_mode=NM_RENDER_MODE_SYSMEM;break;
                    case 10: b.color_count=2;break;
                    case 11: if(rot)a._gpuRotLogicalInit=true;else bad._iosurface=true;break;
                }
                pending=true;
                encode(&bad,b,true,i==12);
                assert(b.colors[0].load_action==NM_LOAD_ACTION_DONT_CARE);
                a._gpuRotLogicalInit=false;
            }
        }
    }
    puts("PASS 020 GMEM rotated/private frames, heap, views, rewrap, failed begin, discard, explicit LOAD/CLEAR and PM4 tiles");
}
"""
with tempfile.TemporaryDirectory() as td:
    exe = Path(td) / "frame"
    subprocess.run(["xcrun","--sdk","macosx","clang++","-std=c++20",
                    *(f"-DOPD_RUNTIME_0{i}=1" for i in range(17,21)),
                    "-fsanitize=address,undefined","-fno-sanitize-recover=all",
                    "-I",objc,"-I",metal/"schema/include","-I",pm4/"include",
                    "-I",pm4/"third_party/mesa-registers/generated",
                    *(pm4/"src"/f for f in ["ib_writer.cpp","gmem_a740.cpp","sysmem_3d.cpp","ubwc_a740.cpp"]),
                    "-x","c++","-","-o",exe],text=True,input=code,check=True)
    subprocess.run([exe],check=True)
if len(sys.argv)==2:
    binary=Path(sys.argv[1])/"work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal"
    assert b"nm-opd-frame20: kind=" in binary.read_bytes()
    print("PASS 020 first frame marker in staged Metal")
