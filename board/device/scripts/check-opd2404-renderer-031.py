#!/usr/bin/env python3
"""Exercise the iOS renderer's bounded cache directory choices inside a private host fixture."""
from pathlib import Path
import subprocess, sys, tempfile,runpy
if not __debug__ or len(sys.argv)>2:
    raise SystemExit('usage: check-opd2404-renderer-031.py [build-dir]')
scripts=Path(__file__).resolve().parent
src=(scripts.parents[2]/'metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm').read_text()
helpers=src[src.index('static BOOL nm_v2_probe_writable_dir('):src.index('static NSString *nm_v2_pick_writable_cache_dir(')]
code=r'''
#import <Foundation/Foundation.h>
#include <unistd.h>
#include <fcntl.h>
#include <cassert>
#include <cstring>
#undef TARGET_OS_IPHONE
#define TARGET_OS_IPHONE 1
#define OPD_RUNTIME_031 1
static unsigned last=99;
#define os_log(log,format,kind,route) last=(route)
''' + helpers + r'''
int main(int argc,char **argv){ @autoreleasepool {
    NSFileManager *fm=NSFileManager.defaultManager;
    NSString *tmp=[NSString stringWithUTF8String:argv[1]];
    NSString *base=[tmp stringByAppendingPathComponent:@"Caches"];
    NSString *bundle=@"com.apple.SBRenderer";
    const char *name="SBRendererService";
    NSString *msl=@"NativeAdrenoMetalV2-msl-cache";
    NSString *pcm=@"NativeAdrenoMetalV2-msl-modules";
    BOOL named=NO;
    unsetenv("NATIVE_METAL_DISABLE_DISK_CACHE");
    assert(!opdRendererDir031(fm,base,bundle,msl,"other",&named));
    assert(!opdRendererDir031(fm,base,@"../escape",msl,name,&named));
    assert(!opdRendererDir031(fm,base,@"",msl,name,&named));
    assert(!opdRendererDir031(fm,base,bundle,@"../escape",name,&named));
    assert(!opdRendererDir031(fm,tmp,bundle,msl,name,&named));
    setenv("NATIVE_METAL_DISABLE_DISK_CACHE","1",1);
    assert(!opdRendererDir031(fm,base,bundle,msl,name,&named));
    unsetenv("NATIVE_METAL_DISABLE_DISK_CACHE");
    assert(![fm fileExistsAtPath:base]);
    NSString *p=opdRendererDir031(fm,base,bundle,msl,name,&named);
    assert(named && p && last==1 && [p hasPrefix:base]);
    assert([fm contentsOfDirectoryAtPath:p error:nil].count==0);
    assert([opdRendererDir031(fm,base,bundle,msl,name,&named) isEqual:p]);
    NSString *p2=opdRendererDir031(fm,base,bundle,pcm,name,nullptr);
    assert(p2 && ![p2 isEqual:p] && [p2 hasPrefix:base]);
    NSString *b=@"com.apple.springboard.SBRendererService";
    NSString *q=[base stringByAppendingPathComponent:b];
    assert([fm createDirectoryAtPath:q withIntermediateDirectories:NO attributes:nil error:nil]);
    assert([fm createFileAtPath:[q stringByAppendingPathComponent:@"com.apple.metal"] contents:nil attributes:nil]);
    p=opdRendererDir031(fm,base,b,msl,name,&named);
    assert(p && !named && last==2 && [p isEqual:[q stringByAppendingPathComponent:msl]]);
    b=@"com.apple.SBRendererService";
    assert([fm createFileAtPath:[base stringByAppendingPathComponent:b] contents:nil attributes:nil]);
    assert(!opdRendererDir031(fm,base,b,msl,name,&named) && last==0);
} }
'''
with tempfile.TemporaryDirectory() as td:
    exe=Path(td)/'verify'
    subprocess.run(['xcrun','--sdk','macosx','clang++','-std=c++20','-fobjc-arc','-fno-exceptions',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-framework','Foundation','-x','objective-c++','-','-o',exe],input=code,text=True,check=True)
    subprocess.run([exe,td],check=True)
if len(sys.argv)==2:
    assert b'nm-opd-cache31:' in (Path(sys.argv[1])/'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal').read_bytes()
summarize=runpy.run_path(str(scripts/'report-opd2404-22G100.py'))['summarize']
d=summarize(['nm-opd-cache31: msl=0 route=0','nm-opd-cache31: msl=1 route=2'])['last_driver_fields']
assert d['nm-opd-cache31-0']['route']=='0' and d['nm-opd-cache31-1']['route']=='2'
print("PASS 031 renderer-owned MSL and module cache selection, repeated lookup, conflicts, fallback, disabled and unrelated processes")
