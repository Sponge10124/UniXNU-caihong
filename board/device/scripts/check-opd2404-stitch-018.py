#!/usr/bin/env python3
"""Exercise only the capped, metadata-only req14 failure report on macOS."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Run with assertions enabled and optionally a build directory")
root = Path(__file__).resolve().parents[3]
image = root / "build/ipsw/22G100/043-19485-102.dmg"
if image.is_file():
    # This CIKL kernel lives in PhotoImaging's string table, outside the
    # stand-alone .metallib files. Read just the declaration and its context.
    with image.open("rb") as stream:
        stream.seek(732967642)
        context = stream.read(2800)
    assert context.startswith(b"kernel vec4 ipt_from_srgb(__sample im)\n{")
    assert b"PIIPTHueChromaFilter.m" in context
    print("PASS 22G100 PhotoImaging declares one sample")
src = (root / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm").read_text()
pos = src.index("NSString *diagnosis = compilerErr.localizedDescription;")
body = src[pos:src.index("#endif", pos)]
assert "%s" not in body and "%@" not in body and "request." not in body
test = r"""
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <atomic>
#include <cassert>
#define NMV2_LOCK(fn) @synchronized(fn)
@interface NMV2Function : NSObject {
@public
    NSString *_name,*_specializedName;
    NSData *_specializedBitcodeData;
    id _constantValuesSnapshot;
    NSSet *_declaredFunctionConstantIndices;
    NSArray *_stitchArguments;
}
@end
@implementation NMV2Function
- (void)_ensureStitchReflection {}
@end
@interface SecondArg : NSObject
@end
@implementation SecondArg
- (MTLBindingType)type {return MTLBindingTypeBuffer;}
@end
static unsigned hits=0;
static void report(unsigned nodes,unsigned inputs,unsigned matches,int airr,int second,unsigned flags) {
    assert(nodes==1 && inputs==1 && matches==1);
    assert(second==(hits==2 ? int(MTLBindingTypeBuffer) : -1));
    assert(airr==(hits ? int(hits) : -1) && flags==(hits ? 9u : 0u));
    ++hits;
}
#define os_log(log,format,...) report(__VA_ARGS__)
static void emit(NSError *compilerErr,NSArray *graphs,NSArray *resolvedFuncs) {
""" + body + r"""
}
int main(){ @autoreleasepool {
    auto *fn=[NMV2Function new];
    fn->_name=@"ipt_from_srgb";
    auto *arg=[[MTLFunctionStitchingInputNode alloc] initWithArgumentIndex:0];
    auto *node=[[MTLFunctionStitchingFunctionNode alloc] initWithName:fn->_name arguments:@[arg] controlDependencies:@[]];
    auto *g=[[MTLFunctionStitchingGraph alloc] initWithFunctionName:@"test" nodes:@[node] outputNode:node attributes:@[]];
    auto *e=[NSError errorWithDomain:@"test" code:3 userInfo:@{NSLocalizedDescriptionKey:
        @"node 'node_22' is defined with 1 input(s), but the corresponding function 'ipt_from_srgb' takes 2 parameter(s)"}];
    emit(nil,@[g],@[fn]); assert(!hits);
    emit(e,@[g],@[fn]); assert(hits==1);
    fn->_stitchArguments=@[arg];
    fn->_constantValuesSnapshot=@1;
    fn->_specializedBitcodeData=[NSData dataWithBytes:"a" length:1];
    emit(e,@[g],@[fn]); assert(hits==2);
    fn->_stitchArguments=@[arg,[SecondArg new]];
    for(unsigned i=0;i<12;++i)emit(e,@[g],@[fn]);
    assert(hits==3 && node.arguments.count==1 && node.arguments[0]==arg);
    puts("PASS 018 req14 graph metadata, no input mutation, three reports maximum");
}}
"""
with tempfile.TemporaryDirectory() as td:
    exe = Path(td) / "stitch"
    subprocess.run(["xcrun","--sdk","macosx","clang++","-std=c++17","-fobjc-arc",
                    "-Wall","-Wextra","-Werror","-framework","Foundation","-framework","Metal",
                    "-x","objective-c++","-","-o",exe],input=test,text=True,check=True)
    subprocess.run([exe],check=True)
if len(sys.argv)==2:
    bundle = Path(sys.argv[1]) / "work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal"
    assert b"nm-opd-stitch: nodes=" in bundle.read_bytes()
    print("PASS 018 stitched failure report in Metal bundle")
