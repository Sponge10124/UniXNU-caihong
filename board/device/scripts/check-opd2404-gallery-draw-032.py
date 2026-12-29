#!/usr/bin/env python3
"""Offline syntax and replay validation. The production tree is read-only."""
import os
from pathlib import Path
import subprocess as sp
import tempfile

assert __debug__
here = Path(__file__).resolve().parent
root = next(x for x in here.parents if (x/'metal/NativeMetal-fuxi').is_dir())
m = root / 'metal/NativeMetal-fuxi'
inc = m / 'objc/NativeAdrenoMetalV2'
src = inc/'NativeAdrenoMetalV2.mm'
with tempfile.TemporaryDirectory() as td:
    wd = Path(td)
    mm = wd/'candidate.mm'
    mm.write_text(src.read_text())
    s=mm.read_text()
    assert s.index('opdGalleryDraw032(self, drawTail)') > s.index('message:@"nm_v2_batch_commit_draw_bundle failed"')
    sdk=sp.check_output(['xcrun','--sdk','iphoneos','--show-sdk-path'],text=True).strip()
    defs='SERVICES_009 COMPOSITE_011 POSTER_012 HEAP_013'.split()+['RUNTIME_%03d'%i for i in [14,15,16,17,18,19,20,23,24,27,28,29,30,31,32]]
    sp.run(['xcrun','--sdk','iphoneos','clang++','-target','arm64e-apple-ios18.6',
        '-isysroot',sdk,'-std=c++20','-fsyntax-only','-fno-exceptions','-fno-objc-exceptions',
        '-fobjc-arc','-DNDEBUG=1','-DNM_V2_HAS_AIR_COMPILER=1','-DNM_V2_HAS_AIR_CACHE=1',
        '-DOPD_POOL_AUDIT_030=1',*['-DOPD_'+x+'=1' for x in defs],
        '-Wno-deprecated-declarations','-Wno-unguarded-availability-new','-Wno-unguarded-availability',
        '-I',m/'schema/include','-I',m/'cpp/pm4-a740/include','-I',m/'cpp/air-to-nir/include','-I',inc,mm],cwd=wd,check=True)
    print('arm64e Objective-C++ syntax OK')
    code=r"""
#include <cassert>
#include <cstring>
#include <cstdint>
#include <cstddef>
#include <initializer_list>
#define NM_PRIM_TRIANGLE_STRIP 1
#define NM_PRIM_TRIANGLE_LIST 2
"""
    code+=s[s.index('static unsigned opdQuad032('):s.index('static __attribute__((noinline)) void opdGalleryDraw032(')]
    code+=r"""
int main() {
    static const unsigned seq[]={0,1,2,2,1,3};
    for (unsigned count : {4u,6u}) {
        const unsigned prim = count==4 ? 1 : 2;
        const unsigned length = count*16;
        for (unsigned d=0;d<8;d++) {
            uint8_t buf[97]={};
            for(unsigned i=0; i<count; ++i) {
                const unsigned p=count==4 ? i : seq[i];
                unsigned uv = (d&4 ? (((p&1)<<1) | (p>>1)) : p) ^ (d&3);
                float a[4] = {p&1 ? 1.f : -1.f, p&2 ? -1.f : 1.f,
                              uv&1 ? 1.f : 0.f, uv&2 ? 1.f : 0.f};
                memcpy(buf+1+16*i,a,16);
            }
            assert(opdQuad032(buf,1+length,1,length,count,prim)==d+1);
            assert(!opdQuad032(buf,length,1,length,count,prim));
            assert(!opdQuad032(buf,1+length,1,length-1,count,prim));
            assert(!opdQuad032(buf,1+length,1,length,count,3-prim));
            assert(!opdQuad032(nullptr,1+length,1,length,count,prim));
            assert(!opdQuad032(buf,1+length,UINT64_MAX,length,count,prim));
            assert(!opdQuad032(buf,1+length,1,length,0xffffffffu,prim));
            uint8_t bad[97]{};
            memcpy(bad,buf,sizeof(buf));
            memset(bad+1+8,255,4);
            assert(!opdQuad032(bad,sizeof(bad),1,length,count,prim));
            memcpy(bad,buf,sizeof(buf));
            memcpy(bad+1+8,bad+1+16+8,8);
            assert(!opdQuad032(bad,sizeof(bad),1,length,count,prim));
            memcpy(bad,buf,sizeof(buf));
            memcpy(bad+1,bad+1+16,16);
            assert(!opdQuad032(bad,sizeof(bad),1,length,count,prim));
            if (count==6) {
                memcpy(bad,buf,sizeof(buf));
                memcpy(bad+1+16*3,bad+1,16);
                assert(!opdQuad032(bad,sizeof(bad),1,length,count,prim));
            }
        }
    }
}
"""
    exe=wd/'check-quad'
    sp.run(['xcrun','--sdk','macosx','clang++','-std=c++20','-O1','-x','c++','-',
        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-o',exe],
        cwd=wd,input=code,text=True,check=True)
    sp.run([exe],cwd=wd,check=True)
    print('Host ASan/UBSan raw-quad replay OK: all 8 mappings x 2 primitives, invalid shapes and ranges')

