#!/usr/bin/env python3
"""Exercise both PhotoImaging wash graphs using production adaptation and modeled Metal compilation."""
from pathlib import Path
import json
import re
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv)>2:
    raise SystemExit("Expected host assertions and optional output directory")
root=Path(__file__).resolve().parents[3]
base=root/'metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2'
mm=(base/'NativeAdrenoMetalV2.mm').read_text()
assert 'opdRememberWash020(lib->_functions,source,options);' in mm
assert 'functions:adapted retryGraphs:nil' in mm
# Share only the mock reflection types with the request-14 regression.
fixture=Path(__file__).with_name('check-opd2404-stitch-019.py').read_text()
types=fixture[fixture.index('#import <Metal/Metal.h>'):fixture.index('static NSString *original=')]
test=types+r'''
static NSString *duo=@"ipt_color_wash_duo_fixed", *hue=@"ipt_hue_chroma_color_wash";
static NSDictionary *bodies;
static NSMutableDictionary *symbols;
static NSString *baseExpected, *washExpected;
static MTLCompileOptions *baseOptions, *washOptions;
static unsigned calls, mode;
@interface Library:NSObject
@property BOOL wash;
@end
@implementation Library
- (id)newFunctionWithDescriptor:(MTLFunctionDescriptor *)d error:(NSError **)e {
    NMV2Function *old=symbols[d.name];
    assert(old && (opdWashArity020(d.name)!=0)==self.wash);
    assert(d.constantValues && d.options==old->_options);
    NMV2Function *v=[NMV2Function new];v->_name=d.name;
    NSMutableArray *args=[old.arguments mutableCopy];[args removeLastObject];
    if(mode==2 && self.wash) args[1]=arg(@"wrong",1);
    v.arguments=args;
    return v;
}
@end
@interface Device:NSObject
@end
@implementation Device
- (id)newLibraryWithSource:(NSString *)s options:(MTLCompileOptions *)o error:(NSError **)e {
    bool wash=++calls==2;
    assert(calls<=2 && [s isEqualToString:wash ? washExpected : baseExpected]);
    assert(o.languageVersion==(wash ? washOptions : baseOptions).languageVersion);
    if(wash && mode==1) return nil;
    Library *lib=[Library new]; lib.wash=wash; return lib;
}
@end

static void check(NSString *effect) {
    Device *dev=[Device new];
    bool isDuo=[effect isEqualToString:duo];
    NSUInteger total=isDuo ? 23 : 27;
    NSArray *names=isDuo ? @[effect,@"ipt_from_srgb",@"ipt_to_srgb"] :
        @[effect,@"ipt_from_srgb",@"ipt_to_hue_chroma",@"ipt_from_hue_chroma",@"ipt_to_srgb"];
    symbols=[NSMutableDictionary dictionary];
    auto *functions=[NSMutableArray array], *nodes=[NSMutableArray array];
    auto *raw=[NSMutableString string], *trim=[NSMutableString string];
    auto *input=[[MTLFunctionStitchingInputNode alloc] initWithArgumentIndex:0];
    NSString *washRaw=nil;
    for(NSString *name in names) {
        NMV2Function *fn=[NMV2Function new];fn->_name=name;
        fn->_constantValuesSnapshot=[MTLFunctionConstantValues new];
        NSUInteger n=opdWashArity020(name) ?: 1;
        auto *params=[NSMutableArray array], *args=[NSMutableArray array], *edges=[NSMutableArray array];
        for(NSUInteger i=0;i<n;i++) {
            NSString *label=i ? [NSString stringWithFormat:@"c%lu",(unsigned long)i-1] : @"s";
            [params addObject:[(i?@"float3 " : @"float4 ") stringByAppendingString:label]];
            [args addObject:arg(label,i)]; [edges addObject:input];
        }
        [args addObject:arg(@"_dst",n)];fn.arguments=args;
        NSString *prefix=[NSString stringWithFormat:@"[[stitchable]] float4 %@(%@",name,[params componentsJoinedByString:@", "]];
        NSString *suffix=[@") " stringByAppendingString:bodies[name] ?: @"{return s;}"];
        NSString *before=[[prefix stringByAppendingString:@", coreimage::destination _dst"] stringByAppendingString:suffix];
        NSString *after=[prefix stringByAppendingString:suffix];
        if([name isEqualToString:effect]) {washRaw=before;washExpected=after;}
        else {[raw appendString:before];[trim appendString:after];}
        for(int k=0;k<2;k++)
            [nodes addObject:[[MTLFunctionStitchingFunctionNode alloc] initWithName:name arguments:edges controlDependencies:@[]]];
        symbols[name]=fn;[functions addObject:fn];
    }
    baseExpected=trim;
    baseOptions=[MTLCompileOptions new];baseOptions.languageVersion=MTLLanguageVersion2_3;
    washOptions=[MTLCompileOptions new];washOptions.languageVersion=MTLLanguageVersion2_4;
    NSArray *baseRecipe=@[raw,baseOptions];
    for(NSUInteger i=1;i<functions.count;i++) ((NMV2Function *)functions[i])->_opdCIRecipe019=baseRecipe;
    NMV2Function *wash=functions[0];
    NMV2Function *other=[NMV2Function new];other->_name=@"ipt_unrelated";
    NSDictionary *washSymbols=@{effect:wash, other->_name:other};
    opdRememberWash020(washSymbols,washRaw,washOptions);
    assert(wash->_opdCIRecipe019 && !other->_opdCIRecipe019);
    while(functions.count<total) {
        NMV2Function *aux=[NMV2Function new];
        aux->_name=[NSString stringWithFormat:@"_ci_aux%lu",(unsigned long)functions.count];
        [functions addObject:aux];
    }
    OpdCIReason019 reason=OpdCIGraph;
    auto trial=[&](){
        calls=0;
        auto *g=[[MTLFunctionStitchingGraph alloc] initWithFunctionName:@"graph" nodes:nodes outputNode:nodes.lastObject attributes:@[]];
        return opdColorFunctions019((id<MTLDevice>)dev,@[g],functions,reason);
    };
    mode=0;
    NSArray *result=trial();
    assert(reason==OpdCIOk && result.count==total && calls==2);
    for(NSUInteger i=0;i<total;i++) {
        if(i<names.count) assert([result[i] arguments].count+1==[functions[i] arguments].count);
        else assert(result[i]==functions[i]);
    }
    mode=1;assert(!trial() && reason==OpdCIWashCompile && calls==2);
    mode=2;assert(!trial() && reason==OpdCIWashABI && calls==2);mode=0;
    NSArray *recipe=wash->_opdCIRecipe019;
    wash->_opdCIRecipe019=nil;assert(!trial() && reason==OpdCINoWashRecipe && !calls);
    NSString *usingDest=[washRaw stringByReplacingOccurrencesOfString:@"return" withString:@"_dst.coord();return"];
    opdRememberWash020(washSymbols,usingDest,washOptions);
    assert(!trial() && reason==OpdCIWashSource && !calls);
    wash->_opdCIRecipe019=recipe;
    wash->_declaredFunctionConstantIndices=[NSSet setWithObject:@1];assert(!trial() && !calls);
    wash->_declaredFunctionConstantIndices=nil;
    [functions addObject:wash];assert(!trial() && reason==OpdCIWashGraph && !calls);[functions removeLastObject];
    [nodes addObject:[[MTLFunctionStitchingFunctionNode alloc] initWithName:effect arguments:@[input] controlDependencies:@[]]];
    assert(!trial() && reason==OpdCIGraph && !calls);
    assert(!opdColorVariant019(washRaw,effect,isDuo ? 2 : 3));
    printf("PASS 020 %lu-function model, repeated nodes, exact source groups, fallback and ABI guards\n",(unsigned long)total);
}
int main(int argc,char **argv){@autoreleasepool{
    if(argc==2) {
        bodies=[NSJSONSerialization JSONObjectWithData:[NSData dataWithContentsOfFile:[NSString stringWithUTF8String:argv[1]]] options:0 error:nullptr];
        assert(bodies[duo] && bodies[hue]);
    }
    check(duo);check(hue);
}}
'''
with tempfile.TemporaryDirectory() as td:
    binary=Path(td)/'wash020'
    subprocess.run(['xcrun','--sdk','macosx','clang++','-std=c++20','-fobjc-arc','-Wall','-Wextra','-Werror',
                    '-DOPD_RUNTIME_020=1','-framework','Foundation','-framework','Metal','-I',base,
                    '-x','objective-c++','-','-o',binary],input=test,text=True,check=True)
    args=[binary]
    image=root/'build/ipsw/22G100/043-19485-102.dmg'
    if image.is_file():
        # Runtime models only the declaration envelope and return bindings.
        # Keep the installed CIKL bodies local and assert byte preservation.
        with image.open('rb') as fp:
            fp.seek(733071595)
            text=fp.read(5100).split(b'\0',1)[0].decode()
        extract={}
        for name,params,body in re.findall(r'kernel\s+vec4\s+(ipt_\w+)\(([^)]*)\)\s*(\{[^{}]+\})',text):
            if name in ('ipt_color_wash_duo_fixed','ipt_hue_chroma_color_wash'):
                assert params.count(',')==(2 if 'duo' in name else 1)
                extract[name]=body
        assert len(extract)==2
        cases=Path(td)/'wash.json'
        cases.write_text(json.dumps(extract))
        args.append(cases)
    subprocess.run(args,check=True)
if len(sys.argv)==2:
    lib=(Path(sys.argv[1])/'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal').read_bytes()
    for marker in (b'nm-opd-ci019: variant=',b'ipt_color_wash_duo_fixed\0',b'ipt_hue_chroma_color_wash\0'):
        assert marker in lib, marker
    print('PASS 020 both bounded wash symbols and native DAG retry in staged Metal bundle')
