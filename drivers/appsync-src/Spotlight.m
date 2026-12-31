// SpringBoard only. Set R5_UI_LOG to 0 to silence this module.
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#import <dlfcn.h>
#ifndef R5_UI_LOG
#define R5_UI_LOG 1
#endif
#define OPD_SEARCH(fmt, ...) do { if (R5_UI_LOG) NSLog(@"[UniXNU-FIX][Stage-4][Spotlight] " fmt, ##__VA_ARGS__); } while (0)

@interface NSObject (OPDSpotlight24A446)
- (id)searchPresentableViewController;
- (id)windowScene;
- (id)screen;
+ (id)mainScreen;
- (NSInteger)activationState;
- (BOOL)isViewLoaded;
- (void)loadViewIfNeeded;
- (double)spotlightBackgroundWeighting;
@end

static char opdSearchBackdropKey, opdSearchStartKey;
static NSMapTable *opdSearchWaiting;
static unsigned opdSearchSkipped;
static BOOL opdSearchABI(Class cls, SEL key, const char *abi) {
    Method m=class_getInstanceMethod(cls,key);
    return m && !strcmp(method_getTypeEncoding(m),abi);
}

static BOOL opdSearchOnMainScreen(id scene) {
    Class screens=NSClassFromString(@"UIScreen");
    if (![screens respondsToSelector:@selector(mainScreen)] ||
        ![scene respondsToSelector:@selector(screen)]) return NO;
    id main=[screens mainScreen];
    return main && [scene screen]==main;
}

static void opdWarmSearch(id home, id vc) {
    // SBHomeScreenController requests .view at 0x2252de390. Let UIKit create
    // the presentation properties at idle, never during touch tracking. Do
    // not request a scene, keyboard, content or appearance transition.
    __weak id weakHome=home, weakVC=vc;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,350*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
        [[NSRunLoop mainRunLoop] performInModes:@[NSDefaultRunLoopMode] block:^{
            id owner=weakHome, live=weakVC;
            if (!owner || !live || [owner searchPresentableViewController]!=live || [live isViewLoaded]) return;
            id scene=[owner windowScene];
            if (!scene || ([scene respondsToSelector:@selector(activationState)] && [scene activationState]!=0)) {
                // The launch scene can still be inactive at the original 350 ms
                // deadline. Keep weak references and wait for real activation.
                [opdSearchWaiting setObject:live forKey:owner];
                return;
            }
            if (![scene respondsToSelector:@selector(activationState)] || !opdSearchOnMainScreen(scene)) return;
            double start=NSProcessInfo.processInfo.systemUptime;
            [live loadViewIfNeeded];
            OPD_SEARCH("%@idle view load ms=%.1f",[live isViewLoaded] ? @"" : @"FALLBACK ",
                       (NSProcessInfo.processInfo.systemUptime-start)*1000.);
        }];
    });
}

static void opdSearchActivated(id scene) {
    if (!scene) return;
    for (id owner in opdSearchWaiting.keyEnumerator.allObjects) {
        id live=[opdSearchWaiting objectForKey:owner];
        if (live && [owner windowScene]!=scene) continue;
        [opdSearchWaiting removeObjectForKey:owner];
        if (live && [owner searchPresentableViewController]==live && ![live isViewLoaded])
            opdWarmSearch(owner,live);
    }
}

static void opdSearchInstall(unsigned retry) {
    Class home=NSClassFromString(@"SBHomeScreenController");
    Class present=NSClassFromString(@"SBSpotlightPresentableViewController");
    Class backdrop=NSClassFromString(@"SBSearchBackdropView");
    if ((!home || !present || !backdrop) && retry<8) {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,250*NSEC_PER_MSEC),dispatch_get_main_queue(),
                       ^{ opdSearchInstall(retry+1); });
        return;
    }
    SEL change=sel_registerName("setSearchPresentableViewController:");
    SEL background=sel_registerName("backgroundViewForSpotlightPresentableViewController:");
    SEL weight=sel_registerName("setSpotlightBackgroundWeighting:");
    SEL will=sel_registerName("searchPresenterWillPresentSearch:animated:");
    SEL did=sel_registerName("searchPresenterDidPresentSearch:");
    if (!opdSearchABI(home,change,"v24@0:8@16") ||
        !opdSearchABI(home,@selector(searchPresentableViewController),"@16@0:8") ||
        !opdSearchABI(home,@selector(windowScene),"@16@0:8") ||
        !opdSearchABI(present,@selector(isViewLoaded),"B16@0:8") ||
        !opdSearchABI(present,@selector(loadViewIfNeeded),"v16@0:8") ||
        !opdSearchABI(home,background,"@24@0:8@16") ||
        !opdSearchABI(backdrop,weight,"v24@0:8d16") ||
        !opdSearchABI(backdrop,@selector(spotlightBackgroundWeighting),"d16@0:8") ||
        !opdSearchABI(home,will,"v28@0:8@16B24") || !opdSearchABI(home,did,"v24@0:8@16")) {
        OPD_SEARCH("FALLBACK 24A446 ABI unavailable");
        return;
    }
    CFStringRef const *notice=(CFStringRef const *)dlsym(RTLD_DEFAULT,"UISceneDidActivateNotification");
    if (notice && *notice) {
        opdSearchWaiting=[NSMapTable weakToWeakObjectsMapTable];
        [[NSNotificationCenter defaultCenter] addObserverForName:(__bridge NSString *)*notice
            object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note) {
                opdSearchActivated(note.object);
            }];
    }
    Method setting=class_getInstanceMethod(home,change);
    void (*set)(id,SEL,id)=(void (*)(id,SEL,id))method_getImplementation(setting);
    class_replaceMethod(home,change,imp_implementationWithBlock(^(id owner,id vc) {
        set(owner,change,vc);
        if (!NSThread.isMainThread) return;
        [opdSearchWaiting removeObjectForKey:owner];
        if ([vc isKindOfClass:present] && ![vc isViewLoaded]) opdWarmSearch(owner,vc);
    }),method_getTypeEncoding(setting));

    // Only mark the backdrop built by the Home Screen delegate. Lock Screen
    // and transient overlays use separate presentation and blur paths.
    Method factory=class_getInstanceMethod(home,background);
    id (*create)(id,SEL,id)=(id (*)(id,SEL,id))method_getImplementation(factory);
    class_replaceMethod(home,background,imp_implementationWithBlock(^id(id owner,id vc) {
        id view=create(owner,background,vc);
        if (NSThread.isMainThread && [view isKindOfClass:backdrop]) {
            BOOL eligible=[vc isKindOfClass:present] && [owner searchPresentableViewController]==vc &&
                          opdSearchOnMainScreen([owner windowScene]);
            objc_setAssociatedObject(view,&opdSearchBackdropKey,eligible?@YES:nil,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        }
        return view;
    }),method_getTypeEncoding(factory));
    Method blur=class_getInstanceMethod(backdrop,weight);
    void (*apply)(id,SEL,double)=(void (*)(id,SEL,double))method_getImplementation(blur);
    class_replaceMethod(backdrop,weight,imp_implementationWithBlock(^(id view,double value) {
        // 0x2250ef580 converts progress back to weighting in both directions.
        // Keep exact endpoints and read native state, including reversals.
        if (value>0. && value<1. && NSThread.isMainThread && objc_getAssociatedObject(view,&opdSearchBackdropKey)) {
            double previous=[view spotlightBackgroundWeighting];
            if (previous>0. && previous<1. && __builtin_fabs(previous-value)<1./255.) {
                ++opdSearchSkipped;
                return;
            }
        }
        apply(view,weight,value);
    }),method_getTypeEncoding(blur));

    Method a=class_getInstanceMethod(home,will), b=class_getInstanceMethod(home,did);
    void (*begin)(id,SEL,id,BOOL)=(void (*)(id,SEL,id,BOOL))method_getImplementation(a);
    void (*finish)(id,SEL,id)=(void (*)(id,SEL,id))method_getImplementation(b);
    class_replaceMethod(home,will,imp_implementationWithBlock(^(id owner,id presenter,BOOL animated) {
        double start=NSProcessInfo.processInfo.systemUptime;
        objc_setAssociatedObject(owner,&opdSearchStartKey,@(start),OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        opdSearchSkipped=0;
        begin(owner,will,presenter,animated);
        double ms=(NSProcessInfo.processInfo.systemUptime-start)*1000.;
        if (ms>16.) OPD_SEARCH("willPresent main_ms=%.1f",ms);
    }),method_getTypeEncoding(a));
    class_replaceMethod(home,did,imp_implementationWithBlock(^(id owner,id presenter) {
        finish(owner,did,presenter);
        NSNumber *start=objc_getAssociatedObject(owner,&opdSearchStartKey);
        if (start) OPD_SEARCH("presented elapsed_ms=%.1f blur_coalesced=%u",
            (NSProcessInfo.processInfo.systemUptime-start.doubleValue)*1000.,opdSearchSkipped);
        objc_setAssociatedObject(owner,&opdSearchStartKey,nil,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    }),method_getTypeEncoding(b));
    OPD_SEARCH("home idle preload and blur coalescing installed");
}

__attribute__((constructor)) static void opdSearchStart(void) {
    if (!strcmp(getprogname(),"SpringBoard"))
        dispatch_async(dispatch_get_main_queue(), ^{ opdSearchInstall(0); });
}
