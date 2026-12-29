#!/usr/bin/env python3
"""Replay 026 Photos inputs and poster transformations on the host."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
from unittest.mock import patch
from opd2404_poster019 import stage_lookup019

if not __debug__ or len(sys.argv)>2:
    raise SystemExit("Expected assertions and optional output directory")
root=Path(__file__).resolve().parents[3]
driver=root/'metal/NativeMetal-fuxi'
pm4=driver/'cpp/pm4-a740'
mm=(driver/'objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm').read_text()
def section(start,end):
    i=mm.index(start)
    return mm[i:mm.index(end,i)]

# Adapted from the OPD2404 iPadOS 27 local 540 descriptor replay.
MOCK = r"""
#include "pm4_a740/descriptors_a740.h"
#include "pm4_a740/mesa_a740_regs.hpp"
#include <cassert>
#include <utility>
#include <initializer_list>
using BOOL = bool;
using NSUInteger = size_t;
using IOReturn = int;
using OSType = uint32_t;
constexpr bool YES = true, NO = false, nil = false;
constexpr int kIOReturnSuccess = 0, kIOSurfaceLockReadOnly = 1;
constexpr unsigned MTLPixelFormatInvalid = 0, MTLTextureUsageShaderRead = 1,
                   MTLTextureUsageShaderWrite = 2, MTLTextureUsageRenderTarget = 4;
#define NM_V2_HAS_AIR_COMPILER 1
#define OPD_RUNTIME_027 1
constexpr unsigned MTLTextureType2D=2;
#define nm_v2_desc_rotation(d) ((d).rot)
#define nm_v2_oslog_err(...) ((void)0)
#define nm_v2_log_nil_tex(...) ((void)0)
struct Desc { unsigned width, height, usage=1, pixelFormat=540, textureType=2, arrayLength=1, mipmapLevelCount=1, sampleCount=1, rot=0; };
struct Surface {
    uint32_t fourCC;
    size_t width[2], height[2], pitch[2], bpe[2] = {1,2};
    char bytes[2]{};
    unsigned locks=0;
};
#define IOSurfaceGetPixelFormat(s) (s.fourCC)
#define IOSurfaceLock(s,...) ((s).locks++,0)
#define IOSurfaceUnlock(s,...) ((s).locks--)
#define IOSurfaceGetBaseAddress(s) (&(s).bytes[0])
#define IOSurfaceGetBaseAddressOfPlane(s,i) (&(s).bytes[i])
#define IOSurfaceGetBytesPerRow(s) ((s).pitch[0])
#define IOSurfaceGetBytesPerRowOfPlane(s,i) ((s).pitch[i])
#define IOSurfaceGetBytesPerElementOfPlane(s,i) ((s).bpe[i])
#define IOSurfaceGetWidth(s) ((s).width[0])
#define IOSurfaceGetHeight(s) ((s).height[0])
#define IOSurfaceGetWidthOfPlane(s,i) ((s).width[i])
#define IOSurfaceGetHeightOfPlane(s,i) ((s).height[i])
"""

CASES = r"""
static bool native(Desc desc, Surface &iosurface, size_t planeCount=2, size_t plane=0) {
    /* select */
    IOSurfaceUnlock(iosurface, kIOSurfaceLockReadOnly, nullptr);
    if (!bindBiPlanarYCbCr || convertYCbCr) return false;
    assert(!ycbcrSplitPlanes && ycbcrSubsampleX==2 && ycbcrSubsampleY==2);
    assert(ycbcrFmt == (surfFourCC == '420f' ? NM_FMT_YCBCR_420F : NM_FMT_YCBCR_420V));
    const size_t uvW=(desc.width+1)/2, uvH=(desc.height+1)/2;
    if (!nm_v2_validate_iosurface_plane_rows(bpr, planeHeight, bpr*planeHeight,
                                             desc.width,desc.height,1,false,nullptr) ||
        !nm_v2_validate_iosurface_plane_rows(plane1Bpr, plane1Height, plane1Bpr*plane1Height,
                                             uvW,uvH,2,false,nullptr)) return false;
    NmA740TextureDescParams p{};
    p.gpu_va = 0x100000000ULL;
    p.plane1_gpu_va = 0x100100000ULL;
    p.width=desc.width; p.height=desc.height;
    p.depth_or_layers=p.mip_levels=p.sample_count=1;
    p.stride_bytes=bpr; p.plane1_stride_bytes=plane1Bpr;
    p.layout=NM_LAYOUT_LINEAR; p.tex_type=NM_A740_TEX_2D;
    p.pixel_format=ycbcrFmt;
    p.chroma_midpoint_x=p.chroma_midpoint_y=1;
    uint32_t w[16]{};
    const uint8_t swiz[] = { NM_A740_SWIZ_RED,NM_A740_SWIZ_GREEN,NM_A740_SWIZ_BLUE,NM_A740_SWIZ_ALPHA };
    assert(nm_a740_pack_texture_descriptor_ex(&p,swiz,0.0f,w)==NM_EMIT_OK);
    assert((w[0]&A6XX_TEX_MEMOBJ_0_FMT__MASK)==A6XX_TEX_MEMOBJ_0_FMT(FMT6_R8_G8B8_2PLANE_420_UNORM));
    assert((w[0]&A6XX_TEX_MEMOBJ_0_SWIZ_X__MASK)==A6XX_TEX_MEMOBJ_0_SWIZ_X(A6XX_TEX_Z));
    assert((w[0]&A6XX_TEX_MEMOBJ_0_SWIZ_Y__MASK)==A6XX_TEX_MEMOBJ_0_SWIZ_Y(A6XX_TEX_X));
    assert((w[0]&A6XX_TEX_MEMOBJ_0_SWIZ_Z__MASK)==A6XX_TEX_MEMOBJ_0_SWIZ_Z(A6XX_TEX_Y));
    assert((w[0]&A6XX_TEX_MEMOBJ_0_CHROMA_MIDPOINT_X) && (w[0]&A6XX_TEX_MEMOBJ_0_CHROMA_MIDPOINT_Y));
    assert(w[6]==A6XX_TEX_MEMOBJ_6_PLANE_PITCH(plane1Bpr) && w[7]==0x100000u && w[8]==1);
    return true;
}
int main() {
    for(unsigned fmt : {'420v','420f'}) {
        for(auto [w,h] : {std::pair{360u,510u},std::pair{510u,360u},std::pair{640u,896u},std::pair{358u,500u},std::pair{336u,470u}}) {
            unsigned pitch = (w+63u)&~63u;
            Surface s{fmt, {w,w/2}, {h,h/2}, {pitch,pitch}};
            assert(native({w,h},s));
            for(unsigned usage: {0u,2u,3u,4u,5u,16u}) assert(!native({w,h,usage},s));
            assert(!native({w,h},s,1) && !native({w,h},s,2,1));
            for(unsigned other: {0u,10u,30u,500u,503u,539u,541u}) assert(!native({w,h,1,other},s));
            assert(!native({w,h,1,540,3},s) && !native({w,h,1,540,2,2},s));
            assert(!native({w,h,1,540,2,1,1,1,3},s));
            assert(!native({w,h,1,540,2,1,2},s));
            auto bad=s; bad.width[1]--; assert(!native({w,h},bad) && !bad.locks);
            bad=s; bad.height[1]--; assert(!native({w,h},bad));
            bad=s; bad.pitch[1]=w-1; assert(!native({w,h},bad));
            bad=s; bad.bpe[0]=2; assert(!native({w,h},bad) && !bad.locks);
            bad=s; bad.bpe[1]=4; assert(!native({w,h},bad) && !bad.locks);
            for(auto cc: {'x420','xf20','444f','422v','&8f0','-8v0','BGRA'}) {
                bad=s; bad.fourCC=cc; assert(!native({w,h},bad) && !bad.locks);
            }
            assert(!s.locks);
        }
    }
}
"""

helper=section('static inline BOOL nm_v2_validate_iosurface_plane_rows(', '// Shareable textures.')
selector=section('const OSType surfFourCC = IOSurfaceGetPixelFormat(iosurface);',
                 'const size_t allocSize = IOSurfaceGetAllocSize(iosurface);')
method=section('const OSType surfFourCC = IOSurfaceGetPixelFormat(iosurface);','slice:(NSUInteger)slice {')
assert method.count('if (convertYCbCr) {')==3
assert method.count('tex->_plane1Res = plane1Info;')==2
assert method.count('tex->_isImmutableGpuRo = raw420;')==2
assert mm.count('sp.chroma_linear = 1u;')==2
assert 'p.plane1_gpu_va = _plane1Res.gpu_va;' in mm
assert 'p.plane1_stride_bytes = (uint32_t)_plane1BytesPerRow;' in mm
with tempfile.TemporaryDirectory(prefix='opd-gallery-027-') as td:
    exe=Path(td)/'gallery027'
    cmd=['xcrun','--sdk','macosx','clang++','-std=c++20','-O1','-fsanitize=address,undefined',
         '-fno-sanitize-recover=all','-Wl,-dead_strip','-I',driver/'schema/include','-I',pm4/'include',
         '-isystem',pm4/'third_party/mesa-registers/generated',
         pm4/'src/descriptors_a740.cpp',pm4/'src/ubwc_a740.cpp','-x','c++','-','-o',exe]
    subprocess.run(cmd,input=MOCK+helper+CASES.replace('/* select */',selector),text=True,check=True)
    subprocess.run([exe],check=True)
    print('PASS 027 Photos 540 dual-plane bounds, 360x510 and 510x360, 420f/v Adreno descriptors and rejection cases')
rot=section('static inline uint8_t nm_v2_resolve_iosurface_rot_mode(', '// Only full-size linear BGRA snapshots')
rot=rot[:rot.rindex('#if OPD_RUNTIME_020')]
for owner in ('planeHeight:activePhysH','physWidth:(p0RotMode ? activePhysW',
              '_gpuRotPhysW = (uint32_t)activePhysW','_gpuRotPhysH = (uint32_t)activePhysH'):
    assert owner in method
rotation=r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
using NSUInteger=size_t;
#define OPD_RUNTIME_024 1
#define OPD_RUNTIME_027 1
''' + rot + r'''
int main() {
    for (size_t w : {3000u,2120u,1500u,1060u}) {
        const size_t h=w==3000?2120:w==2120?3000:w==1500?1060:1500;
        const size_t pitch=(h+63)&~size_t(63), rows=(w+63)&~size_t(63);
        assert(!nm_v2_resolve_iosurface_rot_mode(0,w,h,pitch,rows));
        for(unsigned raw : {1u,3u}) {
            auto turn=nm_v2_resolve_iosurface_rot_mode(raw,w,h,pitch,rows);
            size_t x=pitch,y=rows;
            assert(!opdActivePlane027(0,w,h,x,y) && x==pitch && y==rows);
            assert(opdActivePlane027(turn,w,h,x,y) && x==h && y==w);
            std::vector<uint32_t> logical(w*h), phys(pitch*rows,UINT32_MAX), result(w*h);
            for(size_t i=0;i<w*h;++i) logical[i]=unsigned(i);
            nm_v2_rotate_writeback_plane((uint8_t *)phys.data(),pitch*4,x,y,
                (const uint8_t *)logical.data(),w*4,w,h,4,turn);
            for(size_t j=0;j<rows;++j) for(size_t i=0;i<pitch;++i) {
                auto value=phys[j*pitch+i];
                if(i>=h || j>=w) assert(value==UINT32_MAX);
                else assert(value==(raw==3 ? i*w+(w-1-j) : (h-1-i)*w+j));
            }
            nm_v2_rotate_upload_plane((uint8_t *)result.data(),w*4,w,h,
                (const uint8_t *)phys.data(),pitch*4,x,y,4,turn);
            assert(result==logical);
        }
    }
}
'''
with tempfile.TemporaryDirectory(prefix='opd-poster-027-') as td:
    folder=Path(td)
    flags=['xcrun','--sdk','macosx','clang++','-std=c++20','-O2','-fsanitize=address,undefined',
           '-fno-sanitize-recover=all','-I',folder,'-x','c++','-','-o',folder/'check']
    subprocess.run(flags,input=rotation,text=True,check=True)
    subprocess.run([folder/'check'],check=True)
    print('PASS 027 active image rotation and untouched padding, both orientations, 1x/2x')
    # Compile the actual staged decision with synthetic VFS lookup structures.
    src=folder/'in.c'
    dst=folder/'out.c'
    src.write_text('char native_lookup_log[160][112];\nerror = copyinstr(\n'
                   'assert((resolve_flags & RESOLVE_CHECKED) && (resolve_prefix_len == 0));\n'
                   'error = mac_vnode_check_lookup_preflight')
    for version in ('0','1'):
        with patch.dict(os.environ,OPD_RUNTIME_027=version):
            stage_lookup019(src,dst)
        stage=dst.read_text()
        assert ('#define OPD_RUNTIME_027 1' in stage)==(version=='1')
        lookup=stage[stage.index('if (__improbable'):stage.index('error = mac_vnode_check_lookup_preflight')]
        source=r'''
#include <string>
#include <cstring>
#include <cassert>
#include <sys/types.h>
#include "OpdPosterCache019.h"
#define __improbable(x) (x)
#define UIO_SEG_IS_USER_SPACE(x) (x)
#define os_atomic_inc_orig(p,o) ((*(p))++)
#define MAXPATHLEN 1024
#define MAXCOMLEN 16
#define LOOKUP 0
static unsigned opd2404_poster_reads027;
#define proc_selfname(out,n) snprintf(out,n,"%s",process)
static std::string run(const char *process, std::string s, bool user=true) {
    struct {size_t ni_pathlen;bool ni_segflg;} nd{s.size()+1,user},*ndp=&nd;
    struct {char *cn_pnbuf;unsigned cn_nameiop;} cn{s.data(),0},*cnp=&cn;
''' +lookup+r'''
    assert(strlen(cn.cn_pnbuf)+1==nd.ni_pathlen);
    return cn.cn_pnbuf;
}
int main() {
    const std::string uid="12345678-ABCD-1234-ABCD-0123456789AB";
    const auto dir="/var/mobile/Containers/Data/Application/"+uid;
    const auto cache=dir+"/Library/Caches/MappedImageCache/PBFPosterSnapshotReservation global cache/";
    const auto stem="%2Fvar%2Fmobile%2FContainers%2FData%2FApplication%2F"+uid+
        "%2Ftmp%2FPFTemporaryDirectory%2Fcom.apple.MercuryPoster%2Fconfigurations%2F"+uid+
        "%2Fversions%2F0%2FSNAPSHOT_SWITCHER_FULLQUALITY-dC(b[{{0, 0}, {1060, 1500}}]-s[2.000000]-o[";
    std::string prev;
    for(auto axis:{"1","3"}) {
        unsigned before=opd2404_poster_reads027;
        auto leaf=stem+axis+"]-ui[1]-ax[0]-s[0])-cP("+std::string(64,'a')+").atx.cpbitmap";
        auto s=cache+leaf;
        auto local=run("PosterBoard",s);
        assert(local.starts_with(cache+"opd19-") && local!=prev);
        prev=local;
        assert(run("Other",s)==s && run("SpringBoard",s,false)==s);
        auto reader=run("SpringBoard",s);
#if OPD_RUNTIME_027
        assert(reader==local && run("PhotosPosterProvider",s)==local);
        assert(opd2404_poster_reads027==before+1);
        run("PosterBoard",dir+"/tmp/"+leaf+".aB3xY6");
        assert(opd2404_poster_reads027==before+1);
        assert(run("SBRendererService",dir+"/tmp/"+leaf+".aB3xY6")==
               dir+"/tmp/"+local.substr(cache.size())+".aB3xY6");
#else
        assert(reader!=local && reader.starts_with(cache+"opd24-"));
#endif
        auto other=s.replace(s.find("ui[1]"),5,"ui[2]");
        assert(run("SpringBoard",other)==run("PosterBoard",other));
    }
}
'''
        subprocess.run(flags+['-DOPD_RUNTIME_027='+version],input=source,text=True,check=True)
        subprocess.run([folder/'check'],stdout=subprocess.DEVNULL,check=True)
    print('PASS 027 reproduced old cross-process cache mismatch and verified same keys with distinct orientations')
if len(sys.argv)==2:
    out=Path(sys.argv[1])
    lib=(out/'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal').read_bytes()
    assert b'unsupported mtlFmt=540 fourCC=' in lib and b'invalid_540_planes' in lib
    assert b'nm-opd-pad27: active=' in lib
    for artifact in (out/'work/vfs_lookup.o',out/'kernel.macho'):
        assert b'cai-poster27: shared=' in artifact.read_bytes()
    print('PASS 027 staged Metal photo imports, rotated bounds, linked kernel poster key consistency')
