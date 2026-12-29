#!/usr/bin/env python3
"""Check returned GPU views for Photos' two-plane textures, before publication."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Expected assertions and optional output directory")
driver = Path(__file__).resolve().parents[3] / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2"
source = (driver / "NativeAdrenoMetalV2.mm").read_text()
start = source.index("const auto opdPair540 =")
check = source[start:source.index("#endif", start)]
assert source.count("raw420 && !opdPair540(") == 2
assert source.count('"nm-opd-pair28:') == 1
test = r"""
#include "NativeMetalV2FFI.h"
#include <atomic>
#include <cassert>
#include <initializer_list>
static unsigned samples;
#define os_log(...) (++samples)
int main() {
    /* paired views */
    constexpr uint64_t top = 1ULL << 49;
    NmV2ResourceInfo y{}, uv{};
    y.token_id = 1; uv.token_id = 2;
    y.gpu_va = 0x100000000ULL;
    uv.gpu_va = 0x100100000ULL;
    y.stride_bytes = 384; uv.stride_bytes = 448;
    y.size_bytes = 509*384 + 360;
    uv.size_bytes = 254*448 + 360;
    for (unsigned cc : {'420f', '420v'})
        for (unsigned route = 0; route < 4; ++route)
            for (unsigned i = 0; i < 32; ++i)
                assert(opdPair540(y, uv, 360, 510, 384, 448, route, cc));
    assert(samples == 8);
    const auto ok = [&](NmV2ResourceInfo a, NmV2ResourceInfo b) {
        return opdPair540(a, b, 359, 509, 384, 448, 0, '420v');
    };
    assert(ok(y, uv)); // odd width requires a whole UV pair
    auto b = uv; b.size_bytes--; assert(!ok(y,b));
    b = uv; b.token_id=0; assert(!ok(y,b));
    b = uv; b.gpu_va=y.gpu_va+64; assert(!ok(y,b));
    b = uv; b.gpu_va++; assert(!ok(y,b));
    b = uv; b.gpu_va=top-64; assert(!ok(y,b));
    b = uv; b.gpu_va=top+64; assert(!ok(y,b));
    b = uv; b.stride_bytes=384; assert(!ok(y,b));
    auto a=y; a.size_bytes=508*384+358; assert(!ok(a,uv));
    a=y; a.gpu_va=0; assert(!ok(a,uv));
    a=y; a.gpu_va=uv.gpu_va+64; assert(!ok(a,uv));
    a=y; a.gpu_va=top; assert(!ok(a,uv));
    a=y; a.stride_bytes=0x400000; a.size_bytes=top;
    assert(!opdPair540(a,uv,1,1,a.stride_bytes,448,0,'420f'));
    b=uv; b.stride_bytes=0x1000000;
    assert(!opdPair540(y,b,1,1,384,b.stride_bytes,0,'420f'));
    assert(!opdPair540(y,uv,0,1,384,448,0,'420f'));
    assert(!opdPair540(y,uv,1,1,384,448,4,'420f'));
    assert(samples==8);
}
"""
with tempfile.TemporaryDirectory(prefix="gallery-028-") as tmp:
    exe = Path(tmp) / "check"
    subprocess.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++20", "-O1",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    "-I", driver, "-x", "c++", "-", "-o", exe],
                   input=test.replace("/* paired views */", check), text=True, check=True)
    subprocess.run([exe], check=True)
print("PASS 028 Photos 540 GPU view bounds, overlap, address truncation, strides and capped telemetry")
