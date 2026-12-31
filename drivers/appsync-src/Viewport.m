// 24A446. Keep the original application metadata and SpringBoard grid.
// Set R5_UI_LOG to 0 to silence normal UI diagnostics.
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#import <CoreGraphics/CGGeometry.h>
#ifndef R5_UI_LOG
#define R5_UI_LOG 1
#endif
#define UX_VIEW(fmt, ...) do { if (R5_UI_LOG) NSLog(@"[UniXNU-FIX][Stage-2][Viewport] " fmt, ##__VA_ARGS__); } while (0)

@interface NSObject (OPDViewport24A446)
- (BOOL)supportsDeviceFamily:(NSUInteger)family;
- (NSURL *)bundleURL;
+ (id)mainScreen;
- (CGRect)bounds;
@end

static BOOL (*opdClassic)(id, SEL);

static BOOL opdPanelBounds(CGRect bounds) {
    CGFloat w=bounds.size.width,h=bounds.size.height;
    return (w==1060 && h==1500) || (w==1500 && h==1060);
}

static BOOL opdDisablesClassic(id info, SEL command) {
    if (opdClassic(info,command)) return YES;
    if (![info supportsDeviceFamily:2]) return NO;
    NSURL *url = [info bundleURL];
    if (!url.isFileURL || ![url.pathExtension isEqualToString:@"app"]) return NO;
    static unsigned count;
    unsigned n = __atomic_add_fetch(&count,1u,__ATOMIC_RELAXED);
    if (n<=3) UX_VIEW("iPad family native bounds 1060x1500 uses=%u",n);
    return YES;
}

static BOOL opdMethod(Class cls, SEL sel, const char *abi) {
    Method m=class_getInstanceMethod(cls,sel);
    return m && !strcmp(method_getTypeEncoding(m),abi);
}

static void opdInstallViewport(unsigned retry) {
    Class cls=NSClassFromString(@"SBApplicationInfo");
    Class screen=NSClassFromString(@"UIScreen");
    if ((!cls || !screen) && retry<8) {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 250*NSEC_PER_MSEC),dispatch_get_main_queue(),
                       ^{opdInstallViewport(retry+1);});
        return;
    }
    SEL key=sel_registerName("disablesClassicMode");
    if (!opdMethod(cls,key,"B16@0:8") ||
        !opdMethod(cls,@selector(supportsDeviceFamily:),"B24@0:8Q16") ||
        !opdMethod(cls,@selector(bundleURL),"@16@0:8") ||
        ![screen respondsToSelector:@selector(mainScreen)]) {
        UX_VIEW("FALLBACK ABI unavailable");
        return;
    }
    id panel=[screen mainScreen];
    CGRect bounds=[panel bounds];
    CGFloat w=bounds.size.width,h=bounds.size.height;
    if ((!panel || !w || !h) && !retry) {
        [[NSRunLoop mainRunLoop] performInModes:@[NSDefaultRunLoopMode] block:^{opdInstallViewport(1);}];
        return;
    }
    if (!opdPanelBounds(bounds)) {
        UX_VIEW("FALLBACK unexpected screen %.0fx%.0f",w,h);
        return;
    }
    Method method=class_getInstanceMethod(cls,key);
    opdClassic=(BOOL (*)(id,SEL))method_getImplementation(method);
    // Replacing an inherited Method would also change its superclass.
    class_replaceMethod(cls,key,(IMP)opdDisablesClassic,method_getTypeEncoding(method));
    UX_VIEW("ready %.0fx%.0f",w,h);
}

__attribute__((constructor)) static void opdViewportStart(void) {
    if (strcmp(getprogname(),"SpringBoard")) return;
    dispatch_async(dispatch_get_main_queue(), ^{opdInstallViewport(0);});
}

// 24A446. Only adapt the context returned for the physical OPD2404 screen.
// No platform capability, defaults, external scene or gesture state is changed.
@interface NSObject (OPDWindowScene24A446)
- (id)windowScene;
- (id)screen;
- (BOOL)isMainDisplayWindowScene;
- (BOOL)isContinuityDisplayWindowScene;
- (BOOL)isExternalDisplayWindowScene;
- (BOOL)isExtendedDisplayWindowScene;
+ (id)localDefaults;
- (id)appSwitcherDefaults;
- (BOOL)chamoisWindowingEnabled;
- (BOOL)medusaMultitaskingEnabled;
- (BOOL)flexibleWindowingManualStageCreationShouldRestorePreviousOpenWindows;
- (NSUInteger)baseStyle;
- (BOOL)isAutomaticStageCreationEnabled;
- (id)initWithBaseStyle:(NSUInteger)style automaticStageCreationEnabled:(BOOL)automatic
    restoresPreviouslyOpenWindows:(BOOL)restore;
@end
#define R2_WIN(fmt, ...) do { if (R5_UI_LOG) NSLog(@"[UniXNU-FIX][Stage-R2][Windows] " fmt, ##__VA_ARGS__); } while (0)
static id (*opdNativeContext)(id,SEL);

static id opdWindowContext(id owner,SEL cmd) {
    id original=opdNativeContext(owner,cmd);
    if (!original || !NSThread.isMainThread) return original;
    id scene=[owner windowScene];
    Class screens=NSClassFromString(@"UIScreen");
    if (![screens respondsToSelector:@selector(mainScreen)]) return original;
    id main=[screens mainScreen];
    if (![scene isKindOfClass:NSClassFromString(@"SBWindowScene")] ||
        ![scene isMainDisplayWindowScene] || [scene isExternalDisplayWindowScene] ||
        [scene isExtendedDisplayWindowScene] || [scene isContinuityDisplayWindowScene] ||
        !main || [scene screen]!=main || !opdPanelBounds([main bounds])) return original;
    Class type=object_getClass(original);
    SEL create=@selector(initWithBaseStyle:automaticStageCreationEnabled:restoresPreviouslyOpenWindows:);
    if (!opdMethod(type,@selector(baseStyle),"Q16@0:8") ||
        !opdMethod(type,@selector(isAutomaticStageCreationEnabled),"B16@0:8") ||
        !opdMethod(type,create,"@32@0:8Q16B24B28")) {
        static BOOL logged;
        if(!logged) R2_WIN("FALLBACK context ABI class=%@",type);
        logged=YES;
        return original;
    }
    id defaults=[[NSClassFromString(@"SBDefaults") localDefaults] appSwitcherDefaults];
    Class settings=object_getClass(defaults);
    if (![defaults isKindOfClass:NSClassFromString(@"SBAppSwitcherDefaults")] ||
        !opdMethod(settings,@selector(chamoisWindowingEnabled),"B16@0:8") ||
        !opdMethod(settings,@selector(medusaMultitaskingEnabled),"B16@0:8") ||
        !opdMethod(settings,@selector(flexibleWindowingManualStageCreationShouldRestorePreviousOpenWindows),"B16@0:8")) {
        static BOOL logged;
        if(!logged) R2_WIN("FALLBACK absent native defaults");
        logged=YES;
        return original;
    }
    BOOL automatic=[defaults chamoisWindowingEnabled];
    BOOL manual=!automatic && [defaults medusaMultitaskingEnabled];
    NSInteger choice=automatic?2:manual?1:0;
    static NSInteger previous=-1;
    BOOL changed=previous!=choice;
    previous=choice;
    if(!choice || [original baseStyle]!=0) {
        if(changed) R2_WIN("mode=%ld native style=%lu",(long)choice,(unsigned long)[original baseStyle]);
        return original;
    }
    BOOL restore=manual && [defaults flexibleWindowingManualStageCreationShouldRestorePreviousOpenWindows];
    id adapted=[[type alloc] initWithBaseStyle:1 automaticStageCreationEnabled:automatic
                         restoresPreviouslyOpenWindows:restore];
    if(!adapted || [adapted baseStyle]!=1 || [adapted isAutomaticStageCreationEnabled]!=automatic) {
        if(changed) R2_WIN("FALLBACK rejected mode=%ld",(long)choice);
        return original;
    }
    if(changed) R2_WIN("mode=%ld native=0 selected=1 auto=%d restore=%d",(long)choice,automatic,restore);
    return adapted;
}

static void opdInstallWindowContext(unsigned retry) {
        Class controller=NSClassFromString(@"SBSwitcherController");
        Class scene=NSClassFromString(@"SBWindowScene");
        Class defaults=NSClassFromString(@"SBDefaults");
        SEL generate=sel_registerName("_generateWindowManagementContext");
        if (!opdMethod(controller,generate,"@16@0:8") ||
            !opdMethod(controller,@selector(windowScene),"@16@0:8") ||
            !opdMethod(scene,@selector(screen),"@16@0:8") ||
            !opdMethod(scene,@selector(isMainDisplayWindowScene),"B16@0:8") ||
            !opdMethod(scene,@selector(isExternalDisplayWindowScene),"B16@0:8") ||
            !opdMethod(scene,@selector(isContinuityDisplayWindowScene),"B16@0:8") ||
            !opdMethod(scene,@selector(isExtendedDisplayWindowScene),"B16@0:8") ||
            !opdMethod(object_getClass(defaults),@selector(localDefaults),"@16@0:8") ||
            !opdMethod(object_getClass([defaults localDefaults]),@selector(appSwitcherDefaults),"@16@0:8")) {
            if(!retry) {
                [[NSRunLoop mainRunLoop] performInModes:@[NSDefaultRunLoopMode]
                                                  block:^{opdInstallWindowContext(1);}];
                return;
            }
            R2_WIN("FALLBACK native scene ABI");
            return;
        }
        Method m=class_getInstanceMethod(controller,generate);
        opdNativeContext=(id (*)(id,SEL))method_getImplementation(m);
        class_replaceMethod(controller,generate,(IMP)opdWindowContext,method_getTypeEncoding(m));
        R2_WIN("SpringBoard internal context installed");
}

__attribute__((constructor)) static void opdStartWindowContext(void) {
    if(strcmp(getprogname(),"SpringBoard")) return;
    dispatch_async(dispatch_get_main_queue(), ^{opdInstallWindowContext(0);});
}
