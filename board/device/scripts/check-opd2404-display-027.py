#!/usr/bin/env python3
"""Exercise the 22G100 compositor's sampled attachments and reused GMEM targets."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("usage: check-opd2404-display-027.py [build-dir]")
native = Path(__file__).resolve().parents[3] / "metal/NativeMetal-fuxi"
objc = native / "objc/NativeAdrenoMetalV2"
air = native / "cpp/air-to-nir"
mm = (objc / "NativeAdrenoMetalV2.mm").read_text()
nir = (air / "src/air_to_nir.cpp").read_text()


def part(start, stop, text=mm):
    assert text.count(start) == 1, start
    i = text.index(start)
    return (text[i:text.index(stop, i)].replace("__unsafe_unretained ", "")
            .replace("->_desc.", "->_desc->"))


def function(start):
    return part(start, "\n}") + "\n}\n"


code = r"""
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <vector>
#include "OpdFrameState.h"
#include "OpdCompose019.h"
#include "air_to_nir/opd_panel_map.h"
using namespace nm;
#define NMV2_LOCK_RAW(lock) if (std::lock_guard<std::mutex> guard(lock); true)
#define os_log(...) ((void)0)
using BOOL=bool;
constexpr bool NO=false;
constexpr auto nil=nullptr;
enum {MTLStorageModePrivate,MTLStorageModeMemoryless,MTLTextureType2D,
    NM_LAYOUT_LINEAR,NM_LAYOUT_TILED_6_3,NM_LAYOUT_UBWC_4,
    NM_FMT_BGRA8_UNORM,NM_FMT_BGRA8_UNORM_SRGB,NM_FMT_RGBA8_UNORM,NM_FMT_RGBA8_UNORM_SRGB,
    NM_FMT_RGBA16_FLOAT,NM_FMT_RGB10A2_UNORM,NM_FMT_BGR10A2_UNORM,
    NM_LOAD_ACTION_DONT_CARE,NM_LOAD_ACTION_CLEAR,NM_LOAD_ACTION_LOAD,NM_STORE_ACTION_STORE};
enum {MTLTextureUsageUnknown=0,MTLTextureUsageRenderTarget=4};
struct Surface {unsigned seed=1;};
static unsigned IOSurfaceGetSeed(Surface *s){return s->seed;}
static bool backboard=true;
static bool nm_v2_is_cai_backboard(){return backboard;}
struct NMV2IoSurfaceRoot{
    Surface *_iosurface;
    OpdRotationState _opdRot{};
    std::mutex _cachedGpuRotLock{};
};
struct Desc{
    unsigned width,height,textureType=MTLTextureType2D,sampleCount=1,arrayLength=1,
        mipmapLevelCount=1,storageMode=MTLStorageModePrivate,usage=5;
};
struct NMV2Texture{
    Desc *_desc;
    Surface *_iosurface=nullptr;
    NMV2IoSurfaceRoot *_iosurfaceRoot=nullptr;
    bool _framebufferOnly=false,_isCaiDisplayFramebuffer=false,_gpuRotDirtyForPhys=true,
        _gpuRotLogicalInit=true,_borrowedGpuRotRes=true,_parentTexture=false,_parentBuffer=false,
        _iosurfaceShadowRoot=false,_aliasable=false,_gpuReadOnly=false,_isBufferShadow=false;
    unsigned _iosurfacePlane=0,_gpuRotMode=0,_gpuRotPhysW=0,_gpuRotPhysH=0,
        _layout=NM_LAYOUT_LINEAR,_baseMipLevel=0,_baseArrayLayer=0,_bufferOffset=0,
        _nmPixelFormat=NM_FMT_BGRA8_UNORM,_gpuRotPhysBpr=0;
    uint64_t _bytesPerRow=0;
    struct Res{uint64_t gpu_va,size_bytes;};
    Res _res{0x10000000,1u<<26},_gpuRotPhysView{0x20000000,1u<<26};
    struct {uint64_t relOffset=0,byteExtent=1u<<26;} _gpuRotPhysRange{};
};
struct NMV2CommandBuffer {
    void *_batch=this;
    struct Write{NMV2Texture *texture; uint64_t epoch; unsigned initialSeed; bool stored;};
    std::vector<Write> _opdRotWrites;
    NMV2Texture *_caiLogicalRotTex=nullptr;
};
struct Color{
    unsigned load_action=NM_LOAD_ACTION_DONT_CARE,store_action=NM_STORE_ACTION_STORE;
    unsigned clear_value[4]={1,2,3,4};
};
"""
code += function("static inline BOOL nm_v2_u64_ranges_overlap(")
code += function("static bool opdCurrentWriter(")
code += part("struct CaiSampleMap {", "    static bool eligible(")
code += part("    void sampler(unsigned slot, const uint32_t *desc)", "static_assert(sizeof(CaiSampleMap)")
code += part("enum class OpdBackdrop027", "\n#endif")
code += function("static inline bool opdPanelFrame020(")
code += function("static inline bool opdArmFirstClear023(")
code += "template<class Color>\n" + function("static unsigned opdReuseClear027(")
code += function("static inline void nm_v2_rot_map_log_to_phys(")
code += r"""
enum class AirStage{Fragment,Compute};
struct PointerRef{unsigned metal_index;};
struct nir_def{float x,y;unsigned num_components=2,bit_size=32;};
struct IR {
    int b_;
    struct {AirStage stage=AirStage::Fragment;} entry_;
    CaiSampleMap map;
    nir_def channels[2],delta,pair,bits,edges[2];
    nir_def *nir_imm_int(int*,int x){auto &r=edges[x>=2999];r={float(x),0,1};return &r;}
    nir_def *nir_imm_float(int*,float x){auto &r=edges[x>=3000];r={x,0,1};return &r;}
    nir_def *nir_bcsel(int*,nir_def *b,nir_def *u,nir_def *v){return b->x?u:v;}
    nir_def *nir_channel(int*,nir_def *v,int i){channels[i]={i?v->y:v->x,0,1};return channels+i;}
    nir_def *nir_fsub(int*,nir_def *a,nir_def *b){delta={a->x-b->x,0,1};return &delta;}
    nir_def *nir_isub(int*,nir_def *a,nir_def *b){delta={float(int(a->x)-int(b->x)),0,1};return &delta;}
    nir_def *nir_vec2(int*,nir_def *x,nir_def *y){pair={x->x,y->x};return &pair;}
    nir_def *caiBit(unsigned word,unsigned bit){
        assert(word>=4&&word<12);
        bits={float((map.pixel[word-4]>>(bit&31))&1u),0,1};
        return &bits;
    }
"""
for method in ("nir_def *caiTurnPair(", "nir_def *caiEdge027("):
    code += part(method, "\n    }", nir) + "\n    }\n"
code += r"""
};
void check(unsigned sw,unsigned sh) {
    using Route=OpdBackdrop027;
    Surface panel;
    NMV2IoSurfaceRoot root{&panel};
    NMV2CommandBuffer cb;
    Desc desc{sw,sh}, target{sw/2,sh/2};
    NMV2Texture source{&desc,&panel,&root},dest{&target};
    dest._res.gpu_va=0x30000000;
    source._gpuRotMode=3;
    source._framebufferOnly=true;
    source._gpuRotPhysW=sh;source._gpuRotPhysH=sw;
    source._bytesPerRow=(sw*4+63)&~63u;
    source._gpuRotPhysBpr=(sh*4+63)&~63u;
    cb._opdRotWrites.push_back({&source,root._opdRot.begin(),panel.seed,true});
    NMV2Texture *colors[8]={&dest}, *resolves[8]{};
    auto route=[&](unsigned t=3,bool writable=false,bool feedback=false){
        return opdBackdrop027(&cb,&source,&source,colors,resolves,t,writable,feedback,target.width,target.height);
    };
    assert(route()==Route::Logical);
    IR ir{};
    opdBindBackdrop027(ir.map,route(),sw,sh,target.width,target.height);
    assert(!ir.map.any());
    assert(route(3,true)==Route::Default && route(3,false,true)==Route::Default);
    for(unsigned t=0;t<128;++t) if(t!=3) assert(route(t)==Route::Default);
    ++panel.seed;assert(route()==Route::Default);--panel.seed;
    cb._opdRotWrites[0].stored=false;assert(route()==Route::Default);cb._opdRotWrites[0].stored=true;
    source._gpuRotLogicalInit=false;assert(route()==Route::Default);source._gpuRotLogicalInit=true;
    source._gpuRotMode=1;assert(route()==Route::Default);source._gpuRotMode=3;
    source._gpuRotPhysRange.relOffset=8;assert(route()==Route::Default);source._gpuRotPhysRange.relOffset=0;
    source._gpuRotPhysRange.byteExtent=8;assert(route()==Route::Default);source._gpuRotPhysRange.byteExtent=1u<<26;
    colors[7]=&dest; assert(route()==Route::Default); colors[7]=nullptr;
    resolves[3]=&dest; assert(route()==Route::Default); resolves[3]=nullptr;
    backboard=false; assert(route()==Route::Default); backboard=true;
    dest._res.gpu_va=source._gpuRotPhysView.gpu_va+4;
    assert(route()==Route::Default); dest._res.gpu_va=0x30000000;
    target={sh,sw};
    if(sw==3000){
        assert(route()==Route::Wide);
        opdBindBackdrop027(ir.map,route(),sw,sh,target.width,target.height);
        assert(ir.map.read[0]==8);
    }else{
        assert(route()==Route::Default);
        ir.map.read[0]=8;  // normal 020 panel path
    }
    uint32_t smp[2]={0,0x20};
    for(unsigned i=0;i<256;++i)ir.map.sampler(i,smp);
    assert(ir.map.pixel[7]==(sw==3000?0x1ffu:0xffu));
    assert(ir.caiEdge027({4},false)->x==2119);
    ir.entry_.stage=AirStage::Compute;
    assert(ir.caiEdge027({3},false)->x==2119);
    ir.entry_.stage=AirStage::Fragment;
    nir_def yes{1,0,1},edge=*ir.caiEdge027({3},false),fpEdge=*ir.caiEdge027({3},true);
    assert(edge.x==sw-1 && fpEdge.x==sw);
    for(unsigned y=0;y<sh;++y)for(unsigned x=0;x<sw;++x){
        size_t col,row;
        nm_v2_rot_map_log_to_phys(x,y,sh,sw,3,&col,&row);
        nir_def xy{float(col),float(row)},fp{col+.5f,row+.5f};
        auto loc=*ir.caiTurnPair(&yes,&xy,false,&edge);
        auto center=*ir.caiTurnPair(&yes,&fp,true,&fpEdge);
        assert(loc.x==x && loc.y==y && center.x==x+.5f && center.y==y+.5f);
    }

    auto clear=[&](NMV2Texture &t,bool plain,unsigned action,unsigned store){
        Color c{action,store};
        auto k=opdReuseClear027(c,&t,&t,sw,sh,plain);
        assert(c.store_action==store);
        if(k) {
            assert(action==NM_LOAD_ACTION_DONT_CARE && c.load_action==NM_LOAD_ACTION_CLEAR);
            for(auto z:c.clear_value)assert(!z);
        }else assert(c.load_action==action && c.clear_value[2]==3);
        return k;
    };
    for(unsigned pass=0;pass<3;pass++){
        assert(clear(source,true,NM_LOAD_ACTION_DONT_CARE,NM_STORE_ACTION_STORE)==3);
        assert(!clear(source,false,NM_LOAD_ACTION_DONT_CARE,NM_STORE_ACTION_STORE));
        assert(!clear(source,true,NM_LOAD_ACTION_LOAD,NM_STORE_ACTION_STORE));
        assert(!clear(source,true,NM_LOAD_ACTION_CLEAR,NM_STORE_ACTION_STORE));
        assert(!clear(source,true,NM_LOAD_ACTION_DONT_CARE,99));
    }
    source._gpuRotMode=0;
    source._layout=NM_LAYOUT_UBWC_4;
    assert(clear(source,true,NM_LOAD_ACTION_DONT_CARE,NM_STORE_ACTION_STORE)==2);
    source._iosurface=nullptr;source._iosurfaceRoot=nullptr;source._framebufferOnly=false;
    assert(clear(source,true,NM_LOAD_ACTION_DONT_CARE,NM_STORE_ACTION_STORE)==1);
    source._aliasable=true;assert(!clear(source,true,NM_LOAD_ACTION_DONT_CARE,NM_STORE_ACTION_STORE));
    source._aliasable=false;
    source._gpuReadOnly=true;assert(!clear(source,true,NM_LOAD_ACTION_DONT_CARE,NM_STORE_ACTION_STORE));
    printf("PASS 027 %ux%u logical/scanout decisions, %u texel + center round trips and repeated GMEM clear guards\n",
           sw,sh,sw*sh);
}
int main(){check(2120,3000);check(3000,2120);check(3000,1350);}
"""
assert "caiEdge027(rtex_ptr, false)" in nir and nir.count("caiEdge027(stex_ptr, true)") == 2
assert "backdrop != OpdBackdrop027::Default ||" in mm
assert mm.index("opdFrames[i].prepare(") < mm.index("opdReuseKind = opdReuseClear027(") < mm.index("opdFrames[i].started(")
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/"display"
    subprocess.run(["xcrun","--sdk","macosx","clang++","-std=c++20","-O1","-Wall","-Wextra",
                    "-Werror","-Wno-unused-parameter","-DOPD_RUNTIME_027=1",
                    "-fsanitize=address,undefined","-fno-sanitize-recover=all",
                    "-I",objc,"-I",air/"include","-x","c++","-","-o",exe],
                   input=code,text=True,check=True)
    subprocess.run([exe],check=True)

if len(sys.argv)==2:
    staged = Path(sys.argv[1])/"work/metal/out"
    image = (staged/"NativeAdrenoMetal.bundle/NativeAdrenoMetal").read_bytes()
    for artifact in (image,(staged/"libair_to_nir.a").read_bytes()):
        assert b"-ca-uv513-opd020-display027" in artifact
    for marker in (b"nm-opd-blur27:",b"nm-opd-reuse27:",b"nm-opd-sample20:"):
        assert marker in image,marker
    print("PASS 027 staged backdrop ABI, reuse and panel fallback")

