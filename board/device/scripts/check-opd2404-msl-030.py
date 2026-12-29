#!/usr/bin/env python3
"""Replay the actual renderer cache in a macOS test process with stub directory selection."""
from pathlib import Path
import subprocess, sys, tempfile
if not __debug__ or len(sys.argv)>2:
    raise SystemExit("usage: check-opd2404-msl-030.py [build-dir]")
src=(Path(__file__).resolve().parents[3]/"metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm").read_text()
def part(a,b):
    i=src.index(a)
    return src[i:src.index(b,i)]
code=r'''
#import <Foundation/Foundation.h>
#import <CommonCrypto/CommonDigest.h>
#include <string>
#include <mutex>
#include <thread>
#include <cassert>
#define OPD_RUNTIME_030 1
static const char *proc;
#define getprogname() proc
static NSString *dir;
static NSString *nm_v2_msl_cache_dir(BOOL *b){ *b=NO; return dir; }
static const std::string &nm_v2_kern_osversion(){ static std::string s="22G100"; return s; }
'''
code+=part('static bool opdMslRenderer030()', 'static void opdMslEvent030(')
code+=part('static NSString *nm_v2_msl_cache_path_and_digest(', 'static NSString *nm_v2_msl_cache_path(')
code+=r'''
int main(int n, char **args) { @autoreleasepool {
    proc=args[1];
    unsetenv("NATIVE_METAL_DISABLE_DISK_CACHE");
    if(n>2) setenv("NATIVE_METAL_DISABLE_DISK_CACHE","1",1);
    const bool active=n==2 && !strcmp(proc,"SBRendererService");
    assert(active==opdMslRenderer030());
    uint8_t a[32]{},b[32]{},c[32]{},zero[32]{};
    NSData *src=[@"source" dataUsingEncoding:NSUTF8StringEncoding];
    assert(!nm_v2_msl_cache_path_and_digest(@"A",src,a,nullptr));
    assert((memcmp(a,zero,32)!=0)==active);
    if(!active) return 0;
    nm_v2_msl_cache_path_and_digest(@"B",src,b,nullptr);
    nm_v2_msl_cache_path_and_digest(@"A",[NSData dataWithBytes:"other" length:5],c,nullptr);
    assert(memcmp(a,b,32) && memcmp(a,c,32));
    dir=@"/sample";
    assert(nm_v2_msl_cache_path_and_digest(@"A",src,c,nullptr).length && !memcmp(a,c,32));
    NSMutableData *v=[NSMutableData dataWithLength:32];
    opdMslBytes030(a,v,nil); assert(!opdMslBytes030(a,nil,nil));
    memcpy(v.mutableBytes,"MTLB",4);
    opdMslBytes030(a,v,nil);
    NSData *old=opdMslBytes030(a,nil,nil);
    assert(old && [old isEqual:v] && !opdMslBytes030(b,nil,nil));
    ((char*)v.mutableBytes)[6]='b';
    assert(![old isEqual:v]);
    opdMslBytes030(a,v,nil);
    opdMslBytes030(a,nil,old);
    assert([opdMslBytes030(a,nil,nil) isEqual:v]);
    opdMslBytes030(a,nil,opdMslBytes030(a,nil,nil));
    assert(!opdMslBytes030(a,nil,nil));
    for(int i=0;i<5;i++){ b[0]=i; opdMslBytes030(b,v,nil); }
    b[0]=0;assert(!opdMslBytes030(b,nil,nil));
    for(int i=1;i<5;i++){ b[0]=i; assert(opdMslBytes030(b,nil,nil)); }
    v.length=(2u<<20)+1;opdMslBytes030(a,v,nil);assert(!opdMslBytes030(a,nil,nil));
    v.length=32;
    std::thread workers[4];
    for(auto &w:workers)w=std::thread([&]{ @autoreleasepool {
        for(int k=0;k<1000;k++){ opdMslBytes030(a,v,nil);assert([opdMslBytes030(a,nil,nil) isEqual:v]); }
    }});
    for(auto &w:workers)w.join();
} }
'''
with tempfile.TemporaryDirectory() as td:
    exe=Path(td)/'cache'
    subprocess.run(['xcrun','--sdk','macosx','clang++','-std=c++20','-fobjc-arc','-fno-exceptions',
                    '-Wno-deprecated-declarations','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-framework','Foundation','-x','objective-c++','-','-o',exe],input=code,text=True,check=True)
    for args in (['SBRendererService'],['SBRendererService','off'],['Preferences']):
        subprocess.run([exe,*args],check=True)
if len(sys.argv)==2:
    assert b'nm-opd-msl30:' in (Path(sys.argv[1])/'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal').read_bytes()
print("PASS 030 renderer scope, no-directory keys, flags, source, validation, copy, invalidation, eviction and concurrency")
