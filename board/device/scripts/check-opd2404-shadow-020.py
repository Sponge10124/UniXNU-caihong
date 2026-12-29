#!/usr/bin/env python3
"""Run the actual shadow selection and write gates with a modeled live-root list."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv)>2:
    raise SystemExit('Run with assertions and optional output directory')
root = Path(__file__).resolve().parents[3]
mm = (root/'metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm').read_text()

def part(start,end):
    assert mm.count(start)==1, start
    i=mm.index(start)
    return mm[i:mm.index(end,i)]

select=part('        BOOL geometryConflict = NO;', '        placeholder = [[NMV2IoSurfaceShadowRoot alloc] init];')
select=select.replace(' *r in _liveShadowRoots',' *r : _liveShadowRoots')
select=select.replace('[_shadowCond wait];','return -2;').replace('[_shadowCond unlock];','')
select=select.replace('return matched;', 'return matched==_liveShadowRoots.front()?1:2;')
select=select.replace('return nil;', 'return -1;')
select=select.replace('_diagShadowHitCount.fetch_add(1ULL, std::memory_order_relaxed);','')
select=select.replace('_diagShadowImportFails.fetch_add(1ULL, std::memory_order_relaxed);','')
scope=part('static unsigned opdShadowClass020(', '// Never log a surface ID').replace('desc.','desc->')
guard=part('            // Last line of defense for indirect/graph','\n#endif').replace('[_shadowCond unlock];','')
# The same immutable flags must flow through views, CPU replace, blit,
# render attachments, writable reflected resources and fallback graph usage.
for fragment in ('placeholder->_opdRead020 = readClass020;',
                 'if (p0ShadowRoot && readClass020)', 'if (_isImmutableGpuRo ||',
                 'copyFromTexture:toTexture: cannot write immutable read-only',
                 'copyFromBuffer:toTexture: cannot write immutable read-only',
                 'if (tex->_gpuReadOnly || tex->_isImmutableGpuRo)',
                 'if (texWritable && (tex->_gpuReadOnly || tex->_isImmutableGpuRo))',
                 'return t->_gpuReadOnly || t->_isImmutableGpuRo;',
                 'needsUpload = !r->_shadowHasValidData || (curSeed != r->_lastSyncedSeed) || hasDirectAlias;',
                 'if (!nm_v2_phys_ranges_may_overlap(r->_physRange, d.range)) continue;',
                 'placeholder->_shadowHasValidData = NO;', 'CFRetain(iosurface);'):
    assert fragment in mm,fragment
assert mm.count('view->_isImmutableGpuRo = _isImmutableGpuRo;')>=2
bind=part('    if (p0ShadowRoot && readClass020)', '\n#endif')
assert '_isImmutableGpuRo = YES' in bind and '_gpuReadOnly = YES' in bind

code=r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>
#include <algorithm>
using BOOL=bool;
constexpr bool YES=true,NO=false;
#define nil nullptr
enum {MTLTextureUsageShaderRead=1, MTLPixelFormatBGRA8Unorm=80, MTLPixelFormatBGRA8Unorm_sRGB=81,
      MTLStorageModeShared=0, MTLTextureType2D=2, NM_V2_ERR_UNSUPPORTED=-5,
      NMV2IoSurfaceShadowRootStateCreating=0, NMV2IoSurfaceShadowRootStateActive=1,
      NMV2IoSurfaceShadowRootStateDestroying=2, kNMV2ShadowAccessShadowWrite=2};
struct MTLTextureDescriptor{
    unsigned width=2120,height=3000,usage=1,pixelFormat=80,storageMode=0,textureType=2,
             sampleCount=1,mipmapLevelCount=1,arrayLength=1;
};
using std::size_t;
""" + scope + part('static inline void nm_v2_rot_map_log_to_phys(', '#if defined(__aarch64__)') + r"""
constexpr uint64_t span=12032u*2120;
struct Range{uint64_t iosurfaceId=3,fallbackSurfPtr=0,relOffset=0,byteExtent=span;};
struct NMV2IoSurfaceShadowRoot{
    Range _physRange;
    unsigned _origBpr=12032,_planeHeight=2120,_lastRowCopyBytes=12032,_rotMode=3,_rotBpp=4,
       _physWidth=3000,_shadowWidth=2120,_shadowHeight=3000,_plane=0,_slice=0,_refCount=1,
       _state=1,_pendingCommittedWriteCount=0,_opdRead020=2;
    bool _pendingWriteback=false,_faulted=false;
};
using Root=NMV2IoSurfaceShadowRoot;
static unsigned mask;
static void opdShadowReport020(unsigned m,unsigned,unsigned){mask=m;}
static bool nm_v2_is_cai_backboard(){return true;}
static bool nm_v2_phys_ranges_overlap(Range a,Range b){
    return a.iosurfaceId==b.iosurfaceId && a.relOffset < b.relOffset+b.byteExtent
        && b.relOffset<a.relOffset+a.byteExtent;
}
static bool reserve(Root *r,unsigned flags){
    struct Entry {unsigned _accessFlags;} entry{flags},*e=&entry;
""" + guard + r"""
    return true;
}
// 0 allocates new storage, 1/2 retain exact geometry, -1 rejects, -2 retries.
static int acquire(std::vector<Root*> _liveShadowRoots,Root d){
    int rc=0,*outRc=&rc;
    auto physRange=d._physRange;
    unsigned origBpr=d._origBpr,planeHeight=d._planeHeight,lastRowCopyBytes=d._lastRowCopyBytes,
      rotMode=d._rotMode,rotBpp=d._rotBpp,physWidth=d._physWidth,shadowWidth=d._shadowWidth,
      effShadowH=d._shadowHeight,readClass020=d._opdRead020,plane=d._plane,slice=d._slice;
    unsigned previous020=0;
    bool opdPaired020=false,waitCreating=false;
    mask=0;
    for (;;) {
""" + select + r"""
        return 0;
    }
}
int main(){
    MTLTextureDescriptor desc;
    auto allowed=[](MTLTextureDescriptor t){return opdShadowClass020(&t,0x42475241,3000,2120,12032,span,3);};
    assert(allowed(desc)==2);
    assert(opdShadowClass020(&desc,0x42475241,2120,3000,8704,8704u*3000,2)==2);
    assert(!opdShadowClass020(&desc,0x26424741,3000,2120,12032,span,3));
    assert(!opdShadowClass020(&desc,0x42475241,3000,2120,12032,span-33,3));
    assert(!opdShadowClass020(&desc,0x42475241,3000,2120,12032,span,0));
    assert(!opdShadowClass020(&desc,0x42475241,3000,2120,12000,span,3));
    for(auto member:{&desc.width,&desc.height,&desc.usage,&desc.storageMode,&desc.pixelFormat,
                     &desc.textureType,&desc.sampleCount,&desc.mipmapLevelCount,&desc.arrayLength}){
        unsigned original=*member; *member=5;assert(!allowed(desc));*member=original;
    }
    Root first,second;
    second._rotMode=1;
    assert(acquire({&first},first)==1 && first._refCount==2);
    assert(acquire({&first},second)==(OPD_RUNTIME_020?0:-1));
    assert(first._refCount==2);
    if(!OPD_RUNTIME_020){puts("PASS 019 control rejects second rotation");return 0;}
    for(auto pair:{std::vector<Root*>{&first,&second},std::vector<Root*>{&second,&first}}){
        for(auto *item:pair){
            assert(acquire(pair,*item)==(item==pair.front()?1:2));
            Root write=*item;write._opdRead020=0;
            assert(acquire(pair,write)==-1 && (mask&1));
            assert(item->_opdRead020==2);
            assert(reserve(item,1) && reserve(item,8) && !reserve(item,3) && mask==256);
        }
        Root third=first;third._rotMode=2;third._opdRead020=1;
        assert(acquire(pair,third)==-1 && (mask&64));
    }
    for(unsigned i=0;i<12;++i){
        Root bad=second;
        switch(i){
            case 0:bad._opdRead020=0;break;
            case 1:bad._plane=1;break;
            case 2:bad._slice=1;break;
            case 3:bad._origBpr+=64;break;
            case 4:bad._lastRowCopyBytes--;break;
            case 5:bad._planeHeight--;break;
            case 6:bad._physRange.relOffset++;break;
            case 7:bad._physRange.byteExtent--;break;
            case 8:bad._pendingWriteback=true;break;
            case 9:bad._pendingCommittedWriteCount=1;break;
            case 10:bad._refCount=0;break;
            case 11:bad._rotMode=3;bad._shadowWidth--;break;
        }
        assert(acquire({&bad},first)==-1 && mask);
    }
    Root one=first;one._state=0;assert(acquire({&one},second)==-2);
    one=first;one._opdRead020=0;
    assert(acquire({&first},one)==1 && first._opdRead020==0);
    assert(acquire({&first},second)==-1 && (mask&2));
    assert(reserve(&first,2));
    // A tiny deterministic physical pattern at the four corners must
    // be addressed independently, not borrowed from the opposite rotation.
    for(unsigned x:{0u,2119u})for(unsigned y:{0u,2999u}){
        size_t a,b,c,d;
        nm_v2_rot_map_log_to_phys(x,y,3000,2120,1,&a,&b);
        nm_v2_rot_map_log_to_phys(x,y,3000,2120,3,&c,&d);
        assert(a==2999-y && b==x && c==y && d==2119-x);
        assert((a!=c||b!=d) && a*4+b*12032<span && c*4+d*12032<span);
    }
    puts("PASS 020 shadow pair, exact reuse, peer limit, pending, RO graph/blit and orientation controls");
}
"""
with tempfile.TemporaryDirectory() as td:
    exe=Path(td)/'shadow'
    for value in (0,1):
        sp.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-O1','-fsanitize=address,undefined',
                '-fno-sanitize-recover=all',f'-DOPD_RUNTIME_020={value}','-x','c++','-','-o',exe],
               input=code,text=True,check=True)
        sp.run([exe],check=True)
if len(sys.argv)==2:
    plugin=Path(sys.argv[1])/'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal'
    assert b'nm-opd-shadow20: reject=' in plugin.read_bytes()
    print("PASS 020 rotation shadow marker in staged Metal")
