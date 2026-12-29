#!/usr/bin/env python3
"""Replay the actual framebuffer-fetch hazard checks and preview selection paths."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Run with assertions enabled and optionally a staged directory")
root = Path(__file__).resolve().parents[3]
metal = root / 'metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2'
src = (metal / 'NativeAdrenoMetalV2.mm').read_text()

def part(start, end):
    assert src.count(start) == 1, start
    i = src.index(start)
    return src[i:src.index(end, i)].replace('__unsafe_unretained ', '').replace('->_desc.', '->_desc->')

code = r'''
#include "OpdCompose019.h"
#include <cassert>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <random>
#include <vector>
#define os_log(...) ((void)0)
using BOOL = bool;
static constexpr bool YES=true, NO=false;
static std::atomic<unsigned> opdFbOverflow019{},opdFbOverlap019{},opdFbAvoid019{},opdPreviews019{},opdReverse019{};
struct R {uint32_t x0,y0,x1,y1;};
struct Encoder {
    bool _fbDirtyFullRt=false,_hasDrawnInPass=false, _opdPreciseFb=true, _opdOverflow=false;
    R _fbDirtyRects[16];
    uint32_t _fbDirtyMask=0,_fbDirtyRectCount=0;
    struct S{OpdFbCoverage019 opdFbCoverage;} slots,*_slots=&slots;
    struct P{uint32_t _fsFbFetchMask=0,_fsColorWriteMask=0;} ps,*_pipeline=&ps;
    bool draw(R r, bool fetch, bool write=true, bool full=false) {
        auto [curAx0,curAy0,curAx1,curAy1]=r;
        bool curDrawFullRt=full;
        ps._fsColorWriteMask=write;
        ps._fsFbFetchMask=fetch;
        struct {unsigned flags=0;} bnd;
        constexpr unsigned NM_V2_DRAW_BUNDLE_FB_FETCH_BARRIER=1;
'''
code += part("    BOOL emittedFbBarrier = NO;", "    if (drawTail &&")
code += part("    if (emittedFbBarrier) {", "    if (pipelineJustChanged) _pipelineStateDirty")
code += r'''
        _hasDrawnInPass=true;
        assert(bool(bnd.flags)==emittedFbBarrier);
        return emittedFbBarrier;
    }
};
void feedback() {
    Encoder e;
    R adjacent{2048,0,2112,32},first{0,0,64,32};
    // 8 rows of 26 draws and 8 independent fetches (216 draws).
    unsigned events=0;
    for(unsigned r=0;r<8;++r){
        for(unsigned i=0;i<26;++i)
            e.draw({i*64,r*32,(i+1)*64,(r+1)*32},false);
        events+=e.draw({2048,r*32,2112,(r+1)*32},true,false);
    }
    assert(events==(OPD_RUNTIME_019 ? 0 : 8));
    assert(e.draw(first,true)==bool(OPD_RUNTIME_019));
    assert(e.draw(first,true)); // real overlap always synchronizes
    assert(!e.draw(adjacent,true));
    assert(e.draw(first,true,true,true));
    assert(e.draw(adjacent,true));
    if(!OPD_RUNTIME_019)return;
    // New pass must not see old coverage held in the reused slot table.
    Encoder reentry;
    reentry.slots.opdFbCoverage.write(0,0,4096,3072);
    for(unsigned i=0;i<17;++i)reentry.draw({64*i,0,64*(i+1),32},false);
    assert(!reentry.draw(adjacent,true,false));
    assert(reentry.draw({1024,0,1152,64},true,true));
    assert(reentry.draw({1024,32,1088,96},true,false));
    // Mixed, multi-row scissors extending to the last tile in each axis.
    for (auto dim : {R{0,0,3008,2144}, R{0,0,2176,3008}, R{0,0,4096,3072}}) {
        Encoder a;
        std::vector<R> dirty;
        std::mt19937 rand(19018);
        auto xy=[](uint32_t n, uint32_t q){return (n/q)*q;};
        for(unsigned i=0;i<30000;++i) {
            const uint32_t x=xy(rand()%dim.x1,64),y=xy(rand()%dim.y1,32);
            const auto w=64u * (1u + unsigned(rand()%3));
            const auto h=32u * (1u + unsigned(rand()%5));
            R r{x,y,std::min(x+w,dim.x1),std::min(y+h,dim.y1)};
            bool fetch=(rand()%4==0),write=(rand()%6!=0);
            bool wanted=fetch && std::any_of(dirty.begin(),dirty.end(),[&](R b){
                return r.x0<b.x1 && r.x1>b.x0 && r.y0<b.y1 && r.y1>b.y0;});
            assert(a.draw(r,fetch,write)==wanted);
            if (wanted) dirty.clear();
            if (write) dirty.push_back(r);
        }
    }
    Encoder ordinary;ordinary._opdPreciseFb=false;
    for(unsigned i=0;i<20;++i)ordinary.draw({64*i,0,64*(i+1),32},false);
    assert(ordinary.draw(adjacent,true));
    OpdFbCoverage019 grid{};
    assert(grid.write(4032,3040,4096,3072));
    assert(grid.overlaps(0,0,4096,3072));
    assert(!grid.overlaps(0,0,4032,3072));
    assert(!grid.write(1,1,64,32) && grid.overlaps(0,0,64,1));
    assert(!grid.write(0,0,4096,3104) && grid.overlaps(0,0,4160,32));
}
enum {NM_LAYOUT_LINEAR,NM_LAYOUT_TILED_6_3,NM_FMT_BGRA8_UNORM,MTLTextureType2D,
    NM_LOAD_ACTION_DONT_CARE,NM_LOAD_ACTION_LOAD,NM_LOAD_ACTION_CLEAR,
    NM_RENDER_MODE_GMEM,NM_STORE_ACTION_STORE,MTLTextureUsageShaderRead=1,MTLTextureUsageRenderTarget=4};
struct Desc {
    unsigned width=636,height=900,usage=5,textureType=MTLTextureType2D;
    unsigned sampleCount=1,arrayLength=1,mipmapLevelCount=1;
};
struct NMV2Texture {
    Desc *_desc;
    NMV2Texture *_parentTexture=nullptr;
    int _iosurfaceRoot=0,_iosurface=0;
    bool _framebufferOnly=false,_isCaiDisplayFramebuffer=false,_iosurfaceShadowRoot=false,
      _isBufferShadow=false,_parentBuffer=false,_needsGpuClearOnFirstUse=false,_opdPrivatePreview=false,
      _heap=false;
    unsigned _baseMipLevel=0,_baseArrayLayer=0,_gpuRotMode=0,_layout=NM_LAYOUT_LINEAR,
        _nmPixelFormat=NM_FMT_BGRA8_UNORM,_bytesPerRow=2560,_bufferOffset=0;
    struct Res {uint64_t gpu_va,size_bytes;} _res{0x30000000,2560*900}, _gpuRotPhysView{0x20000000,3000*8704};
    struct Range {uint64_t relOffset,byteExtent,iosurfaceId,vmObjectId;} _physRange{0,2560*900,2,2},
        _gpuRotPhysRange{0,3000*8704,1,1};
};
static bool nm_v2_textures_share_iosurface(NMV2Texture *a,NMV2Texture *b) {
    return a->_iosurface && a->_iosurface==b->_iosurface;
}
'''
code += part('static inline BOOL nm_v2_u64_ranges_overlap(', 'static inline BOOL nm_v2_phys_ranges_overlap(')
code += part('static inline NMV2Texture *opdClearOwner017(', 'static bool opdPortraitRead017(')
code += part('static bool opdPortraitRead017(', '\n#endif\n\n#if OPD_RUNTIME_015')
code += r'''
static unsigned runPass(NMV2Texture *t, unsigned load, unsigned height=900) {
    NMV2Texture *colorTextures[8]={t};
    struct {struct {
        unsigned load_action=0,store_action=NM_STORE_ACTION_STORE;
        unsigned clear_value[4]={61,61,61,61};
    } colors[8]; bool has_depth_stencil=false; unsigned render_mode=NM_RENDER_MODE_GMEM;}rp;
    rp.colors[0].load_action=load;
    unsigned derivedHeight=height,derivedWidth=636,activeColorCount=1,passSampleCount=1,renderArrayLen=1;
    bool resolveMask=false,ssResolveCount=false,hasSepStencil=false,hasVisDesc=false;
'''
code += part('// GPU fast-clear newly-popped pooled >4 MiB', '// Portrait GPU-rotated IOSurface coherence:')
code += part('// Keep the first-use clear armed', '// Only the current command buffer can use')
code += r'''
    const auto &c=rp.colors[0];
    for (auto v:c.clear_value) assert(v==((c.load_action==NM_LOAD_ACTION_CLEAR && load!=NM_LOAD_ACTION_CLEAR)?0u:61u));
    return c.load_action;
}
void preview(){
    assert(opdPreview019(636,900) && opdPreview019(1500,1060));
    assert(!opdPreview019(636,901) && !opdPreview019(2120,3000) && !opdPreview019(UINT64_MAX,3000));
    Desc d;
    NMV2Texture t{&d};
    t._opdPrivatePreview=t._needsGpuClearOnFirstUse=true;
    assert(runPass(&t,NM_LOAD_ACTION_DONT_CARE)==NM_LOAD_ACTION_CLEAR);
    assert(!t._needsGpuClearOnFirstUse);
    NMV2Texture v=t;v._parentTexture=&t;v._opdPrivatePreview=false;
    for(auto *a:{&v,&t}) {
        assert(runPass(a,NM_LOAD_ACTION_LOAD)==NM_LOAD_ACTION_LOAD);
        assert(runPass(a,NM_LOAD_ACTION_CLEAR)==NM_LOAD_ACTION_CLEAR);
        assert(runPass(a,NM_LOAD_ACTION_DONT_CARE)==(OPD_RUNTIME_019?NM_LOAD_ACTION_CLEAR:NM_LOAD_ACTION_DONT_CARE));
        assert(runPass(a,NM_LOAD_ACTION_DONT_CARE,890)==NM_LOAD_ACTION_DONT_CARE);
    }
    t._heap=true;
    assert(runPass(&t,NM_LOAD_ACTION_DONT_CARE)==NM_LOAD_ACTION_DONT_CARE);
    t._heap=false;t._iosurfaceRoot=t._iosurface=2;
    assert(runPass(&t,NM_LOAD_ACTION_DONT_CARE)==NM_LOAD_ACTION_DONT_CARE);
    assert(runPass(&v,NM_LOAD_ACTION_DONT_CARE)==NM_LOAD_ACTION_DONT_CARE);
    Desc ld{3000,2120};
    NMV2Texture src{&ld}; src._iosurface=src._iosurfaceRoot=1;
    src._res={0x10000000,12032*2120};
    for (bool compute:{true,false}) {
        assert(opdPortraitRead017(&src,&t,compute)==bool(OPD_RUNTIME_019));
        for(unsigned i=0;i<11;++i){
            auto bad=t;
            switch(i){
                case 0:bad._physRange.iosurfaceId=1;break;
                case 1:bad._iosurface=1;break;
                case 2:bad._physRange.vmObjectId=1;break;
                case 3:bad._res.gpu_va=src._gpuRotPhysView.gpu_va+64;break;
                case 4:bad._framebufferOnly=true;break;
                case 5:bad._physRange.byteExtent-=2560;break;
                case 6:bad._parentTexture=&t;break;
                case 7:bad._bufferOffset=64;break;
                case 8:bad._iosurfaceShadowRoot=true;break;
                case 9:bad._isCaiDisplayFramebuffer=true;break;
                case 10:bad._gpuRotMode=1;break;
            }
            assert(!opdPortraitRead017(&src,&bad,compute));
        }
    }
}
int main(){
    feedback();preview();
    puts(OPD_RUNTIME_019 ? "PASS 019 216-draw disjoint replay, 90k reference matches, preview clear and reverse guards"
                         : "PASS 018 control: eight disjoint barriers, stale preview and logical reverse read");
}
'''
with tempfile.TemporaryDirectory() as td:
    exe = Path(td) / 'compose'
    for control in [0, 1]:
        sp.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-O1','-I',metal,
                '-DOPD_RUNTIME_017=1','-DOPD_RUNTIME_018=1',f'-DOPD_RUNTIME_019={control}',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all','-x','c++','-','-o',exe],
               input=code,text=True,check=True)
        sp.run([exe],check=True)
if len(sys.argv)==2:
    plugin = Path(sys.argv[1]) / 'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal'
    data = plugin.read_bytes()
    reverse = b'nm-opd-sample20: cs=' if b'-ca-uv513-opd020' in data else b'nm-opd-reverse19:'
    for tag in (b'nm-opd-compose19:',b'nm-opd-preview19:',reverse):
        assert tag in data,tag
    print('PASS 019 capture, preview and framebuffer hazard markers in staged Metal')
