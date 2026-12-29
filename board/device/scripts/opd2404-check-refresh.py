#!/usr/bin/env python3
"""Check 22G100 refresh selection and notification gates without touching the DPU."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
source = (root / 'drivers/opd2404-src/NativeLegacyDisplay.cpp').read_text()


def body(signature, end):
    start = source.index(signature)
    return source[start:source.index(end, start)]


rate = body('extern "C" __attribute__((weak)) unsigned native_legacy_refresh_hz(', '\n}') + '\n}'
register = body('void registerService(IOOptionBits options=0) override', '\n    }') + '\n}'
attributes = body('bool getRefreshAttributes(uint64_t *words,bool fixed) override', '\n    }') + '\n}'
# Run the first gate only. The subsequent register and IRQ accesses need hardware.
gate = body('void padInitVblank(IOWorkLoop *loop)', 'opd2404_vblank_stats[0] = 1;')

cpp = r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#define NATIVE_LEGACY_22G100 1
using IOOptionBits = unsigned;
struct IOWorkLoop {};
static unsigned opd2404_panel_mode[2], panel, vblank, argHz, fixedArg, reports;
static int opd2404_panel_active_hz = 120;
static bool padUseSlots, entered, baseOK = true;
static struct { unsigned enabled; } caiLayout;
static bool PE_get_default(const char *key, unsigned *value, size_t size) {
    assert(size == sizeof(unsigned));
    if (!strcmp(key,"opd2404-panel-120hz")) *value = panel;
    else if (!strcmp(key,"opd2404-dpu-vblank")) *value = vblank;
    else assert(false);
    return *value != 0;
}
static void PE_parse_boot_argn(const char *name, unsigned *value, size_t) {
    if (!strcmp(name,"vsync")) *value = argHz;
    if (!strcmp(name,"vsync-fixed")) *value = fixedArg;
}
static void native_legacy_backend_guard(unsigned,void*,void*) {}
static void native_legacy_set_refresh_properties(void*) { ++reports; }
static void native_legacy_registration_observed(void*) {}
static void native_legacy_vsync_observed(unsigned, unsigned) {}
static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *t) { *t = ns; }
struct IOService { virtual void registerService(IOOptionBits) {} };
struct IOMobileFramebufferLegacy : IOService {
    virtual bool getRefreshAttributes(uint64_t*, bool) { return baseOK; }
};
""" + rate + r"""
struct Display : IOMobileFramebufferLegacy {
    bool primary = true;
""" + register + attributes + gate + r"""
    entered = true;
}
};
int main() {
    Display d;
    panel = fixedArg = 1;
    unsigned checks = 0;
    for (unsigned mode : {0u, 60u, 120u}) {
        opd2404_panel_mode[1] = mode;
        const unsigned expected = mode == 120 ? 120 : 60;
        for (unsigned bits = 0; bits < 8; ++bits) {
            d.primary = bits & 1;
            vblank = (bits >> 1) & 1;
            padUseSlots = bits & 4;
            reports = 0;
            entered = false;
            d.registerService();
            assert(reports == unsigned(d.primary));
            assert(native_legacy_refresh_hz() == expected);
            uint64_t words[4] = {};
            assert(d.getRefreshAttributes(words, false));
            assert(words[0] == (1ull << 32)/expected && words[2] == words[0]);
            assert(words[1] == 1000000000ull/expected && words[3] == words[1]);
            d.padInitVblank(nullptr);
            assert(entered == (mode == 120 && vblank && padUseSlots));
            ++checks;
        }
    }
    panel = 0; argHz = 90; fixedArg = 0; opd2404_panel_mode[1] = 0;
    uint64_t words[] = {0,0,123,456};
    assert(native_legacy_refresh_hz() == 90 && d.getRefreshAttributes(words,false));
    assert(words[2] == 123 && words[3] == 456);
    assert(!d.getRefreshAttributes(nullptr,true));
    baseOK = false;
    assert(!d.getRefreshAttributes(words,true));
    printf("PASS %u panel cases: 60 Hz fallback, 120 Hz, fixed intervals, publication and vblank gate\n",checks);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'check-refresh'
    subprocess.run(['xcrun', '--sdk', 'macosx', 'clang++', '-std=c++17', '-Wall', '-Werror',
                    '-x', 'c++', '-', '-o', exe], input=cpp, text=True, check=True)
    subprocess.run([exe], check=True)
