#pragma once

// Caller holds the device lock. Use the same bounded insertion for both
// the specialized request and its original, unmodified request key.
template<class State>
static void opdRememberStitch019(State *st, NSString *key, id<MTLLibrary> library) {
    if (!st->_stitchedLibCache) st->_stitchedLibCache=[[NSMutableDictionary alloc] init];
    if (st->_stitchedLibCache.count>=64u) [st->_stitchedLibCache removeAllObjects];
    st->_stitchedLibCache[key]=library;
}

enum OpdCIReason019 : unsigned {
    OpdCIOk=0, OpdCIGraph=1, OpdCIMetadata=2, OpdCIBinding=3, OpdCISource=4,
    OpdCICompile=5, OpdCIVariantABI=6, OpdCILink=7,
    OpdCIWashGraph=8, OpdCIWashSource=9, OpdCIWashCompile=10, OpdCIWashABI=11,
    OpdCINoBaseRecipe=12, OpdCINoWashRecipe=13
};

static inline BOOL opdShouldRetryStitch019(NSString *failure, NSString *dag) {
#if OPD_RUNTIME_033
    return ([failure containsString:@"'ipt_"] &&
            [failure containsString:@"takes "] &&
            [failure containsString:@"defined with "] &&
            [dag containsString:@"BUILTIN(THREAD_POSITION_IN_GRID)"]);
#else
    return ([failure containsString:@"'ipt_from_srgb' takes 2 parameter(s)"] &&
            [failure containsString:@"defined with 1 input(s)"] &&
            [dag containsString:@"BUILTIN(THREAD_POSITION_IN_GRID)"]);
#endif
}

#if OPD_RUNTIME_020
// PhotoImaging keeps the two color wash kernels in a separate CIKL source.
// Store the recipe only for the specific entry points consumed by the graphs.
static NSUInteger opdWashArity020(NSString *name) {
    if ([name isEqualToString:@"ipt_color_wash_duo_fixed"]) return 3;
    if ([name isEqualToString:@"ipt_hue_chroma_color_wash"]) return 2;
    return 0;
}
static void opdRememberWash020(NSDictionary<NSString *,NMV2Function *> *functions,
                               NSString *source, MTLCompileOptions *options) {
    if (functions[@"ipt_from_srgb"] ||
        source.length>512*1024 || ![source containsString:@"coreimage::destination _dst"] ||
        ![source containsString:@"[[stitchable]]"]) return;
#if OPD_RUNTIME_024 || OPD_RUNTIME_033
    // Build 024: Also retain recipes for additional PhotoImaging / wallpaper style kernels
    // with an appended unused coreimage::destination _dst parameter.
    BOOL hasTarget = (functions[@"ipt_color_wash_duo_fixed"] || functions[@"ipt_hue_chroma_color_wash"]);
    if (!hasTarget) {
        for (NSString *k in functions) {
            if ([k hasPrefix:@"ipt_"]) { hasTarget = YES; break; }
        }
    }
    if (!hasTarget) return;
    NSArray *recipe=@[[source copy], [options copy] ?: [MTLCompileOptions new]];
    for (NMV2Function *fn in functions.allValues)
        if (opdWashArity020(fn->_name) || [fn->_name hasPrefix:@"ipt_"]) fn->_opdCIRecipe019=recipe;
#else
    if (!functions[@"ipt_color_wash_duo_fixed"] && !functions[@"ipt_hue_chroma_color_wash"]) return;
    NSArray *recipe=@[[source copy], [options copy] ?: [MTLCompileOptions new]];
    for (NMV2Function *fn in functions.allValues)
        if (opdWashArity020(fn->_name)) fn->_opdCIRecipe019=recipe;
#endif
}
#endif

// 22G100's CIKL front end can append a Destination to a pure color function,
// even when the Core Image graph supplies only its public arguments. Build
// a private variant only after the native compiler confirms that mismatch.
// Keep the original library, DAG, samplers, early returns and grid builtins.
static NSString *opdColorVariant019(NSString *source, NSString *name, NSUInteger argc) {
    static NSRegularExpression *signature;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        signature = [NSRegularExpression regularExpressionWithPattern:
#if OPD_RUNTIME_033
            @"\\b(ipt_[A-Za-z0-9_]+)"
#else
            @"\\b(ipt_(?:from_srgb|to_srgb|to_hue_chroma|from_hue_chroma|hue_chroma_scale_hue|hue_chroma_filter_hue|hue_chroma_filter_luma"
#if OPD_RUNTIME_020
            @"|color_wash_duo_fixed|hue_chroma_color_wash"
#endif
            @"))"
#endif
            @"\\s*\\(([^(){};#]+?)(,\\s*coreimage::destination\\s+_dst\\s*)\\)\\s*\\{"
            options:0 error:nullptr];
    });
#if OPD_RUNTIME_033
    bool validArity = argc >= 1 && argc <= 8;
#else
    bool validArity=argc && argc<=2;
#if OPD_RUNTIME_020
    if (NSUInteger wash=opdWashArity020(name)) validArity=argc==wash;
#endif
#endif
    if (!source.length || source.length > 512*1024 || !validArity ||
        ![source containsString:@"[[stitchable]]"]) return nil;
    NSRange full = NSMakeRange(0,source.length);
    NSTextCheckingResult *target = nil;
    for (NSTextCheckingResult *m in [signature matchesInString:source options:0 range:full]) {
        if (![[source substringWithRange:[m rangeAtIndex:1]] isEqualToString:name]) continue;
        if (target) return nil;
        target = m;
    }
    if (!target || [[source substringWithRange:[target rangeAtIndex:2]] componentsSeparatedByString:@","].count != argc)
        return nil;
    // Only the generated, straight-line color kernels. A nested block,
    // comment, directive, literal or use of the destination rejects the
    // specialization. Do not attempt to interpret arbitrary MSL.
    NSUInteger start=NSMaxRange(target.range);
    NSRange tail=NSMakeRange(start,source.length-start);
    NSRange end=[source rangeOfString:@"}" options:0 range:tail];
    if (end.location==NSNotFound) return nil;
    NSString *body=[source substringWithRange:NSMakeRange(start,end.location-start)];
    if (![body containsString:@"return"] || [body containsString:@"_dst"] ||
        [body containsString:@"destCoord"] || [body containsString:@"//"] ||
        [body containsString:@"/*"] || [body rangeOfCharacterFromSet:
            [NSCharacterSet characterSetWithCharactersInString:@"{#\"'\\"]].location!=NSNotFound) return nil;
    return [source stringByReplacingCharactersInRange:[target rangeAtIndex:3] withString:@""];
}

static NSArray<NMV2Function *> *opdColorFunctions019(id<MTLDevice> device,
    NSArray<MTLFunctionStitchingGraph *> *graphs, NSArray<NMV2Function *> *functions,
    OpdCIReason019 &reason) {
#if OPD_RUNTIME_033
    reason = OpdCIGraph;
    if (graphs.count != 1) return nil;
    NSMutableDictionary<NSString *, NSNumber *> *counts = [NSMutableDictionary dictionary];
    for (MTLFunctionStitchingFunctionNode *node in graphs.firstObject.nodes) {
        if (![node isKindOfClass:MTLFunctionStitchingFunctionNode.class] || ![node.name hasPrefix:@"ipt_"]) continue;
        if (node.arguments.count < 1 || node.arguments.count > 8) return nil;
        if (counts[node.name] && counts[node.name].unsignedIntegerValue != node.arguments.count) return nil;
        counts[node.name] = @(node.arguments.count);
    }
    if (!counts.count) return nil;
    {
        NSMutableSet<NSString *> *seen = [NSMutableSet set];
        for (NMV2Function *fn in functions) {
            if (!counts[fn->_name]) continue;
            if ([seen containsObject:fn->_name]) return nil;
            [seen addObject:fn->_name];
        }
    }
    struct Group {
        NSArray *recipe = nil;
        NSString *source = nil;
        id<MTLLibrary> variant = nil;
    };
    Group groups[8];
    unsigned groupCount = 0;
    NSMutableIndexSet *change = [NSMutableIndexSet indexSet];
    for (NSUInteger i = 0; i < functions.count; ++i) {
        NMV2Function *fn = functions[i];
        NSNumber *arity = counts[fn->_name];
        if (!arity) continue;
        reason = OpdCIMetadata;
        NSArray *args = [fn arguments];
        if (args.count == arity.unsignedIntegerValue) {
            [counts removeObjectForKey:fn->_name];
            continue;
        }
        if (args.count != arity.unsignedIntegerValue + 1 || !fn->_opdCIRecipe019 ||
            fn->_declaredFunctionConstantIndices.count || fn->_functionConstantsDictionary.count ||
            (fn->_specializedName.length && ![fn->_specializedName isEqualToString:fn->_name])) return nil;
        reason = OpdCIBinding;
        id<MTLBinding> last = args.lastObject;
        if (![last.name isEqualToString:@"_dst"] || last.type != MTLBindingTypeBuffer ||
            last.index != arity.unsignedIntegerValue) return nil;
        reason = OpdCISource;
        Group *g = nullptr;
        for (unsigned k = 0; k < groupCount; ++k) {
            if (groups[k].recipe == fn->_opdCIRecipe019) { g = &groups[k]; break; }
        }
        if (!g) {
            if (groupCount >= 8) return nil;
            g = &groups[groupCount++];
            g->recipe = fn->_opdCIRecipe019;
            g->source = g->recipe[0];
        }
        g->source = opdColorVariant019(g->source, fn->_name, arity.unsignedIntegerValue);
        if (!g->source) return nil;
        [change addIndex:i];
        [counts removeObjectForKey:fn->_name];
    }
    reason = OpdCIMetadata;
    if (!change.count || counts.count) return nil;
    for (unsigned k = 0; k < groupCount; ++k) {
        reason = k == 0 ? OpdCICompile : OpdCIWashCompile;
        groups[k].variant = [device newLibraryWithSource:groups[k].source options:groups[k].recipe[1] error:nullptr];
        if (!groups[k].variant) return nil;
    }
    NSMutableArray *adapted = [functions mutableCopy];
    for (NSUInteger i = change.firstIndex; i != NSNotFound; i = [change indexGreaterThanIndex:i]) {
        NMV2Function *old = functions[i];
        id<MTLLibrary> variant = nil;
        unsigned gIdx = 0;
        for (unsigned k = 0; k < groupCount; ++k) {
            if (groups[k].recipe == old->_opdCIRecipe019) { variant = groups[k].variant; gIdx = k; break; }
        }
        reason = gIdx == 0 ? OpdCIVariantABI : OpdCIWashABI;
        if (!variant) return nil;
        MTLFunctionDescriptor *desc = [MTLFunctionDescriptor functionDescriptor];
        desc.name = old->_name;
        desc.specializedName = old->_specializedName;
        desc.options = old->_options;
        desc.constantValues = old->_constantValuesSnapshot;
        id replacement = [variant newFunctionWithDescriptor:desc error:nullptr];
        if (![replacement isKindOfClass:NMV2Function.class]) return nil;
        NSArray *after = [(NMV2Function *)replacement arguments], *before = [old arguments];
        if (after.count + 1 != before.count) return nil;
        for (NSUInteger j = 0; j < after.count; ++j) {
            id<MTLBinding> a = after[j], b = before[j];
            if (a.type != b.type || a.index != b.index || ![a.name isEqualToString:b.name]) return nil;
        }
        adapted[i] = replacement;
    }
    reason = OpdCIOk;
    return adapted;
#else
    reason=OpdCIGraph;
    if (graphs.count!=1) return nil;
    NSMutableDictionary<NSString *,NSNumber *> *counts=[NSMutableDictionary dictionary];
    for (MTLFunctionStitchingFunctionNode *node in graphs.firstObject.nodes) {
        if (![node isKindOfClass:MTLFunctionStitchingFunctionNode.class] || ![node.name hasPrefix:@"ipt_"]) continue;
        if (counts[node.name] && counts[node.name].unsignedIntegerValue!=node.arguments.count) return nil;
        counts[node.name]=@(node.arguments.count);
    }
    if (counts[@"ipt_from_srgb"].unsignedIntegerValue!=1) return nil;
    struct Group {
        NSArray *recipe=nil;
        NSString *source=nil;
        id<MTLLibrary> variant=nil;
    } color;
#if OPD_RUNTIME_020
    Group wash;
    NSArray *primary=nil;
    // The same named callees occur in both branches. Require a single
    // unambiguous definition per symbol and one of the two observed IPT sets.
    bool duo=counts[@"ipt_color_wash_duo_fixed"]!=nil;
    bool hasWash=duo || counts[@"ipt_hue_chroma_color_wash"]!=nil;
    if (hasWash) {
        reason=OpdCIWashGraph;
        NSDictionary *expected=duo ?
            @{@"ipt_from_srgb":@1,@"ipt_to_srgb":@1,@"ipt_color_wash_duo_fixed":@3} :
            @{@"ipt_from_srgb":@1,@"ipt_to_srgb":@1,@"ipt_to_hue_chroma":@1,
              @"ipt_from_hue_chroma":@1,@"ipt_hue_chroma_color_wash":@2};
        if (![counts isEqualToDictionary:expected]) return nil;
        NSMutableSet *seen=[NSMutableSet set];
        for (NMV2Function *fn in functions) {
            if (!counts[fn->_name]) continue;
            if ([seen containsObject:fn->_name]) return nil;
            [seen addObject:fn->_name];
            if ([fn->_name isEqualToString:@"ipt_from_srgb"]) primary=fn->_opdCIRecipe019;
        }
        if (seen.count!=counts.count) return nil;
        if (!primary) { reason=OpdCINoBaseRecipe; return nil; }
    }
#endif
    NSMutableIndexSet *change=[NSMutableIndexSet indexSet];
    for (NSUInteger i=0; i<functions.count; ++i) {
        NMV2Function *fn=functions[i];
        NSNumber *arity=counts[fn->_name];
        if (!arity) continue;
        reason=OpdCIMetadata;
        NSArray *args=[fn arguments];
        if (args.count==arity.unsignedIntegerValue) continue;
#if OPD_RUNTIME_020
        if (hasWash && !fn->_opdCIRecipe019) {
            reason=opdWashArity020(fn->_name) ? OpdCINoWashRecipe : OpdCINoBaseRecipe;
            return nil;
        }
#endif
        if (args.count!=arity.unsignedIntegerValue+1 || !fn->_opdCIRecipe019 ||
            fn->_declaredFunctionConstantIndices.count || fn->_functionConstantsDictionary.count ||
            (fn->_specializedName.length && ![fn->_specializedName isEqualToString:fn->_name])) return nil;
        reason=OpdCIBinding;
        id<MTLBinding> last=args.lastObject;
        if (![last.name isEqualToString:@"_dst"] || last.type!=MTLBindingTypeBuffer ||
            last.index!=arity.unsignedIntegerValue) return nil;
        reason=OpdCISource;
        Group *g=&color;
#if OPD_RUNTIME_020
        if (hasWash && opdWashArity020(fn->_name) && fn->_opdCIRecipe019!=primary) {
            g=&wash;
            reason=OpdCIWashSource;
        }
#endif
        if (!g->recipe) { g->recipe=fn->_opdCIRecipe019; g->source=g->recipe[0]; }
        if (g->recipe!=fn->_opdCIRecipe019) return nil;
        g->source=opdColorVariant019(g->source,fn->_name,arity.unsignedIntegerValue);
        if (!g->source) return nil;
        [change addIndex:i];
        [counts removeObjectForKey:fn->_name];
    }
    reason=OpdCIMetadata;
    if (!change.count || counts[@"ipt_from_srgb"]) return nil;
    reason=OpdCICompile;
    color.variant=[device newLibraryWithSource:color.source options:color.recipe[1] error:nullptr];
    if (!color.variant) return nil;
#if OPD_RUNTIME_020
    if (wash.recipe) {
        reason=OpdCIWashCompile;
        wash.variant=[device newLibraryWithSource:wash.source options:wash.recipe[1] error:nullptr];
        if (!wash.variant) return nil;
    }
#endif
    NSMutableArray *adapted=[functions mutableCopy];
    for (NSUInteger i=change.firstIndex;i!=NSNotFound;i=[change indexGreaterThanIndex:i]) {
        NMV2Function *old=functions[i];
        reason=OpdCIVariantABI;
        id<MTLLibrary> variant=color.variant;
#if OPD_RUNTIME_020
        if (wash.recipe && old->_opdCIRecipe019==wash.recipe) {
            reason=OpdCIWashABI;
            variant=wash.variant;
        }
#endif
        MTLFunctionDescriptor *desc=[MTLFunctionDescriptor functionDescriptor];
        desc.name=old->_name;
        desc.specializedName=old->_specializedName;
        desc.options=old->_options;
        desc.constantValues=old->_constantValuesSnapshot;
        id replacement=[variant newFunctionWithDescriptor:desc error:nullptr];
        if (![replacement isKindOfClass:NMV2Function.class]) return nil;
        NSArray *after=[(NMV2Function *)replacement arguments], *before=[old arguments];
        if (after.count+1!=before.count) return nil;
        for (NSUInteger j=0;j<after.count;++j) {
            id<MTLBinding> a=after[j],b=before[j];
            if (a.type!=b.type || a.index!=b.index || ![a.name isEqualToString:b.name]) return nil;
        }
        adapted[i]=replacement;
    }
    reason=OpdCIOk;
    return adapted;
#endif
}
