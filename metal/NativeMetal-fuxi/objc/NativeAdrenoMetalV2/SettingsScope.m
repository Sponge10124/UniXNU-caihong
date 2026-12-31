// Isolate exception cleanup from the renderer, which builds without EH.
// Never catch or replace the client's exception.
#import <Foundation/Foundation.h>

__attribute__((visibility("hidden")))
void opdStorageUpdateWithScope(NSString *slot, id owner, SEL selector, id notification,
                               void (*update)(id, SEL, id)) {
    NSMutableDictionary *dict = NSThread.currentThread.threadDictionary;
    id outer = dict[slot];
    @try {
        dict[slot] = [NSMutableArray arrayWithCapacity:2];
        update(owner, selector, notification);
    } @finally {
        if (outer) dict[slot] = outer;
        else [dict removeObjectForKey:slot];
    }
}

// The optional, ABI-checked CADisplay calls below are owned by
// the port. An immutable display may reject mutation with an NSException.
// Keep this boundary entirely in the exception-enabled translation unit.
#import <objc/message.h>
__attribute__((visibility("hidden")))
int opdNativeModeCall(id display, id properties) {
    @try {
        if (!properties) {
            ((void (*)(id, SEL))objc_msgSend)(display, sel_registerName("update"));
            return 1;
        }
        return ((BOOL (*)(id, SEL, id))objc_msgSend)(display, sel_registerName("setDisplayProperties:"), properties) ? 1 : 0;
    } @catch (NSException *exception) {
        return -1;
    }
}

// An unsupported mode can also fail during property construction.
__attribute__((visibility("hidden")))
id opdNativeModeProperties(Class cls, id mode) {
    @try {
        id props=[[cls alloc] init];
        ((void (*)(id, SEL, id))objc_msgSend)(props, sel_registerName("setCurrentMode:"), mode);
        return props;
    } @catch (NSException *exception) {
        return nil;
    }
}

// currentMode and availableModes may implicitly update the display too.
__attribute__((visibility("hidden")))
id opdNativeModeObject(id obj, SEL selector) {
    @try {
        return ((id (*)(id, SEL))objc_msgSend)(obj, selector);
    } @catch (NSException *exception) {
        return nil;
    }
}

// External/clone flags and the fallback refresh rate can trigger an
// implicit update as well. An exception must never authorize a switch.
__attribute__((visibility("hidden")))
bool opdNativeModeFlag(id obj, SEL selector) {
    @try {
        return ((bool (*)(id, SEL))objc_msgSend)(obj, selector);
    } @catch (NSException *exception) {
        return true;
    }
}
__attribute__((visibility("hidden")))
double opdNativeModeRate(id obj, SEL selector) {
    @try {
        return ((double (*)(id, SEL))objc_msgSend)(obj, selector);
    } @catch (NSException *exception) {
        return -1.;
    }
}
