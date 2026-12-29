#!/usr/bin/env python3
"""Exercise the 019 request-14 color-graph retry. Host compiler service is modeled."""
from pathlib import Path
import re
import subprocess as sp
import sys,tempfile

if not __debug__ or len(sys.argv)>2:
    raise SystemExit("Expected host checks with assertions and optional output directory")
root=Path(__file__).resolve().parents[3]
base=root/'metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2'
mm=(base/'NativeAdrenoMetalV2.mm').read_text()
start=mm.index('// Retry the original native DAG once.')
block=mm[start:mm.index('#endif',start)]
assert 'functions:adapted retryGraphs:nil' in block
assert mm.count('_opdCIRecipe019 = src->_opdCIRecipe019')==2
assert mm.count('_opdCIRecipe019 = proto->_opdCIRecipe019')==2
assert mm.count(', options, source);')>=3
test=r"""
#import <Metal/Metal.h>
#import <Foundation/Foundation.h>
#include <cassert>
#include <atomic>
@interface Arg:NSObject
@property(copy) NSString *name;
@property NSUInteger index;
@property MTLBindingType type;
@end
@implementation Arg
@end
@interface NMV2Function:NSObject {
@public
    NSString *_name,*_specializedName;
    NSArray *_opdCIRecipe019;
    NSSet *_declaredFunctionConstantIndices;
    NSDictionary *_functionConstantsDictionary;
    MTLFunctionOptions _options;
    MTLFunctionConstantValues *_constantValuesSnapshot;
}
@property(copy) NSArray *arguments;
@end
@implementation NMV2Function
@end
#import "OpdCIStitch019.h"

static Arg *arg(NSString *s,NSUInteger i){
    Arg *a=[Arg new];a.name=s;a.index=i;a.type=i==0?(MTLBindingType)28:MTLBindingTypeBuffer;return a;
}
static NSString *original=@"[[stitchable]] float4 ipt_from_srgb(float4 im, coreimage::destination _dst) { return im*0.5f; }";
static NSString *expected=@"[[stitchable]] float4 ipt_from_srgb(float4 im) { return im*0.5f; }";
static NSString *grid=@"NODE(node_0) : FUNCTION(_ci_early_out), BUILTIN(THREAD_POSITION_IN_GRID), *BUFFER_ADDR(BUFFER(CONSTANT, 0), 16);";
@interface MockStitchState:NSObject {
@public
    NSMutableDictionary *_stitchedLibCache;
}
@end
@implementation MockStitchState
@end
#define NMV2_LOCK(st) @synchronized(st)
static unsigned logged[4], nlogged;
#define os_log(log,fmt,variant,linked,code) do { assert(nlogged<4); logged[nlogged++]=(code); } while(0)
static MockStitchState *current;
static unsigned calls, mode;
@interface Device:NSObject
@end
@implementation Device
- (id)newLibraryWithSource:(NSString *)s options:(MTLCompileOptions *)o error:(NSError **)e {
    ++calls; assert([s isEqualToString:expected] && o);
    return mode==1 ? nil:self;
}
- (id)newFunctionWithDescriptor:(MTLFunctionDescriptor *)desc error:(NSError **)e {
    assert([desc.name isEqualToString:@"ipt_from_srgb"] && desc.constantValues);
    NMV2Function *v=[NMV2Function new];
    v->_name=desc.name; v.arguments=@[arg(mode==2?@"other":@"im",0)];
    return v;
}
- (id<MTLLibrary>)_nmV2StitchWithMTLCompilerDag:(NSString *)dag functions:(NSArray *)functions
    retryGraphs:(NSArray *)retryGraphs error:(NSError **)error {
    if (!retryGraphs) {
        assert(dag==grid && functions.count==2 && [[functions[0] arguments] count]==1);
        return mode==3?nil:(id<MTLLibrary>)self;
    }
    NSString *failure=@"node 'node_11' is defined with 1 input(s), but the corresponding function 'ipt_from_srgb' takes 2 parameter(s)";
    MockStitchState *stitchSt=[MockStitchState new];
    current=stitchSt;
    for (unsigned k=0;k<64;++k) {
        opdRememberStitch019(stitchSt,[@(k) stringValue],(id<MTLLibrary>)self);
    }
    assert(stitchSt->_stitchedLibCache.count==64);
    NSString *stitchCacheKey=@"test";
""" + block + r"""
    return nil;
}
@end
int main(int argc,char **argv){@autoreleasepool {
    if(argc==2){
        NSArray *cases=[NSJSONSerialization JSONObjectWithData:
            [NSData dataWithContentsOfFile:[NSString stringWithUTF8String:argv[1]]] options:0 error:nullptr];
        assert(cases.count==7);
        for(NSArray *item in cases) {
            NSString *source=item[0];
            NSString *result=opdColorVariant019(source,item[1],[item[2] unsignedIntegerValue]);
            assert([result isEqualToString:item[3]]);
            NSString *used=[source stringByReplacingOccurrencesOfString:@"return " withString:@"_dst.coord(); return "];
            assert(!opdColorVariant019(used,item[1],[item[2] unsignedIntegerValue]));
        }
        puts("PASS 019 22G100 PhotoImaging CIKL bodies in seven modeled destination signatures, used-coordinate controls");
    }
    NSString *name=@"ipt_from_srgb";
    assert([opdColorVariant019(original,name,1) isEqualToString:expected]);
    assert(!opdColorVariant019(original,name,2));
    assert(!opdColorVariant019(original,@"other",1));
    assert(!opdColorVariant019([original stringByAppendingString:original],name,1));
    for(NSString *bad in @[@"_dst.coord().x",@"destCoord().y",@"mix(im,_dst)",@"/* } */ _dst",@"0; { return _dst.x; }",@"0; // }"]) {
        NSString *v=[original stringByReplacingOccurrencesOfString:@"0.5f" withString:bad];
        assert(!opdColorVariant019(v,name,1));
    }
    NSString *s=@"[[stitchable]] float4 ipt_hue_chroma_scale_hue(float4 ihc, float2 hso, coreimage::destination _dst){return ihc*hso.x;}";
    assert([opdColorVariant019(s,@"ipt_hue_chroma_scale_hue",2)
            isEqualToString:@"[[stitchable]] float4 ipt_hue_chroma_scale_hue(float4 ihc, float2 hso){return ihc*hso.x;}"]);
    Device *dev=[Device new];NMV2Function *main=[NMV2Function new],*aux=[NMV2Function new];
    aux->_name=@"_ci_early_out";main->_name=name;
    main->_opdCIRecipe019=@[original,[MTLCompileOptions new]];
    main->_constantValuesSnapshot=[MTLFunctionConstantValues new];
    Arg *dest=arg(@"_dst",1);main.arguments=@[arg(@"im",0),dest];
    auto *a=[[MTLFunctionStitchingInputNode alloc] initWithArgumentIndex:0];
    auto *node=[[MTLFunctionStitchingFunctionNode alloc] initWithName:name arguments:@[a] controlDependencies:@[]];
    auto *g=[[MTLFunctionStitchingGraph alloc] initWithFunctionName:@"test" nodes:@[node] outputNode:node attributes:@[]];
    NSArray *funcs=@[main,aux],*graphs=@[g];
    auto trial=[&](NSString *dag){
        return [dev _nmV2StitchWithMTLCompilerDag:dag functions:funcs retryGraphs:graphs error:nullptr];
    };
    assert(!trial(@"ordinary graph") && !calls);
    dest.name=@"buffer"; assert(!trial(grid) && !calls); dest.name=@"_dst";
    main->_declaredFunctionConstantIndices=[NSSet setWithObject:@1];assert(!trial(grid)&& !calls);
    main->_declaredFunctionConstantIndices=nil;
    OpdCIReason019 reason=OpdCIOk;
    auto adapt=[&](NSArray *gs) { return opdColorFunctions019((id<MTLDevice>)dev,gs,funcs,reason); };
    assert(!adapt(@[]) && reason==OpdCIGraph);
    main->_opdCIRecipe019=@[expected,[MTLCompileOptions new]];
    assert(!adapt(graphs) && reason==OpdCISource);
    main->_opdCIRecipe019=@[original,[MTLCompileOptions new]];
    for(mode=0;mode<4;mode++) {
        assert((trial(grid)!=nil)==(mode==0));
        assert(calls==mode+1);
        if (!mode) {
            assert(current->_stitchedLibCache.count==1 && current->_stitchedLibCache[@"test"]==dev);
            assert(!current->_stitchedLibCache[@"0"]);
        } else assert(current->_stitchedLibCache.count==64 && !current->_stitchedLibCache[@"test"]);
        assert(main.arguments.count==2 && main.arguments.lastObject==dest && node.arguments.firstObject==a);
    }
    assert(nlogged==4 && logged[0]==OpdCIBinding && logged[1]==OpdCIMetadata &&
           logged[2]==OpdCIOk && logged[3]==OpdCICompile);
    mode=2;assert(!adapt(graphs) && reason==OpdCIVariantABI);
    puts("PASS 019 capped reason codes and retry alias inserted at full cache capacity");
    puts("PASS 019 color graph retry, native grid preservation, used-destination rejection and fallback paths (modeled compiler)");
}}
"""
with tempfile.TemporaryDirectory() as td:
    exe=Path(td)/'stitch019'
    sp.run(['xcrun','--sdk','macosx','clang++','-std=c++20','-fobjc-arc','-Wall','-Wextra','-Werror',
            '-framework','Foundation','-framework','Metal','-I',base,'-x','objective-c++','-','-o',exe],
           input=test,text=True,check=True)
    args=[exe]
    image=root/'build/ipsw/22G100/043-19485-102.dmg'
    if image.is_file():
        import json
        # Only the declaration envelope is modeled. Read the actual CIKL bodies
        # from the local image and verify that every byte is preserved.
        with image.open('rb') as stream:
            stream.seek(732967642)
            data=stream.read(2800).split(b'\0',1)[0].decode('utf8')
        cases=[]
        for n,params,body in re.findall(r'kernel\s+vec4\s+(ipt_\w+)\(([^)]*)\)\s*(\{[^{}]+\})',data):
            prefix='[[stitchable]] float4 '+n+'('+params
            cases.append([prefix+', coreimage::destination _dst)'+body,n,1+params.count(','),prefix+')'+body])
        assert len(cases)==7
        fixture=Path(td)/'input.json'
        fixture.write_text(json.dumps(cases))
        args.append(fixture)
    sp.run(args,check=True)
if len(sys.argv)==2:
    lib=Path(sys.argv[1])/'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal'
    assert b'nm-opd-ci019: variant=' in lib.read_bytes()
    print('PASS 019 native DAG retry marker in staged Metal bundle')
