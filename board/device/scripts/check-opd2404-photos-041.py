#!/usr/bin/env python3
"""Replay the production Metal slot conversion and Photos burst sampling on the host."""
from pathlib import Path
import sys
import subprocess
import tempfile

if not __debug__ or len(sys.argv)>2:
    raise SystemExit("usage: check-opd2404-photos-041.py [build-dir]")
root=Path(__file__).resolve().parents[3]
src=(root/'metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm').read_text()
def span(start,end):
    i=src.index(start)
    return src[i:src.index(end,i)]
helpers=span('static inline bool opdSample038(', 'static inline bool opdIsMercuryPoster(')
slot=span('        const float ox = std::isfinite((float)vp.originX)', '        entries[i].viewport_index = i;')
pool=span('static inline uint64_t nm_v2_owned_pool_max_bytes(', 'static inline size_t nm_v2_owned_pool_max_count(')
pool+=span('static inline uint64_t nm_v2_owned_tex_pool_max_bytes(', 'static inline uint64_t nm_v2_owned_tex_pool_max_single_bytes(')
test=r"""
#include <cassert>
#include <cmath>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
struct MTLViewport { double originX,originY,width,height,znear,zfar; };
struct Scissor { uint64_t x,y,width,height; };
struct Entry {
    float origin_x,origin_y,width,height,znear,zfar;
    uint32_t scissor_x,scissor_y,scissor_w,scissor_h;
};
static bool photos=true;
[[maybe_unused]] static bool opdPhotos038(){return photos;}
static bool nm_v2_large_bo_pool_enabled(){return false;}
static bool nm_v2_is_xlarge_uma_macos(){return false;}
static bool nm_v2_is_window_server_proc(){return false;}
#define os_log(...) do {} while(0)
#if OPD_RUNTIME_038
""" + helpers + pool + r"""
static Entry encode(MTLViewport vp,Scissor sc={0,0,3000,2120},unsigned i=0) {
    const unsigned _renderWidth=3000, _renderHeight=2120;
    Entry entries[16]{};
""" + slot + r"""
    return entries[i];
}
int main(){
    constexpr uint64_t MiB=1024*1024;
    const MTLViewport good = {-1.25,0.75,510,360,1,0};
    auto ok=encode(good,{2999,2119,UINT64_MAX,UINT64_MAX},15);
    assert(ok.width==510 && ok.height==360 && ok.origin_x==-1.25 && ok.origin_y==0.75);
    assert(ok.znear==1 && ok.zfar==0 && ok.scissor_w==1 && ok.scissor_h==1);
    auto bad=good;bad.width=NAN;
    assert(opdSample038(12) && !opdSample038(13) && opdSample038(64));
#if OPD_RUNTIME_041
    for (int i=0;i<6;++i) {
        for (double x:{double(NAN),double(INFINITY),-double(INFINITY),1e100}) {
            auto v=good;
            double *fields[]={&v.originX,&v.originY,&v.width,&v.height,&v.znear,&v.zfar};
            *fields[i]=x;
            const auto e=encode(v,{1,1,360,510},i);
            assert(e.width==1 && e.height==1 && !e.scissor_w && !e.scissor_h);
        }
    }
    assert(!encode({0,0,510,-1,0,1}).scissor_h);
    assert(!encode({3e38,0,3e38,10,0,1}).scissor_w);
    assert(encode(good).scissor_w==3000);
    assert(nm_v2_owned_pool_max_bytes()==32*MiB && nm_v2_owned_tex_pool_max_bytes()==32*MiB);
    constexpr uint64_t ms=1000000;
    for (unsigned n=1;n<=65;n++) assert(opdPhotoSample041(n,ms*n)==opdSample038(n));
    for (unsigned n=66;n<=78;n++) assert(opdPhotoSample041(n,ms*(4600+n))==(n<=77));
    assert(!opdPhotoSample041(79,100*ms));
    puts("PASS 041 malformed Photos slots, next valid slot, idle budgets and burst capture");
#else
    assert(encode(bad).width==3000 && encode(bad).scissor_w==3000);
    puts("PASS reproduced previous non-finite full-width expansion");
#endif
    photos=false;
    assert(encode(bad).width==3000 && encode(bad).scissor_w==3000);
    assert(nm_v2_owned_pool_max_bytes()==64*MiB && nm_v2_owned_tex_pool_max_bytes()==64*MiB);
}
"""
assert 'cb->_opdPhotoTrace041 = opdPhotoSample041' in src
assert '(_opdPhotoTrace041 || !shouldPresent || !fenceRetired)' in src
with tempfile.TemporaryDirectory(prefix='photos041-') as folder:
    for enabled in (0,1):
        exe=Path(folder)/f'photos{enabled}'
        subprocess.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-Wall','-Wextra','-Werror','-O1',
                        '-DOPD_RUNTIME_038=1',f'-DOPD_RUNTIME_041={enabled}',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-x','c++','-','-o',exe],
                       input=test,text=True,check=True)
        subprocess.run([exe],check=True)
if len(sys.argv)==2:
    target=Path(sys.argv[1])/'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal'
    data=target.read_bytes()
    assert all(m in data for m in (b'nm-opd-photo41: invalid=', b'nm-opd-photo38: seq=', b'_opdPhotoTrace041'))
    print('PASS 041 Photos guards and paired observation in Metal')
