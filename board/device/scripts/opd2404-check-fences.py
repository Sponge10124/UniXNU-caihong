#!/usr/bin/env python3
"""Exercise the 22G100 display fence adapter on the host, with and without Adreno."""
import ast
from pathlib import Path
import subprocess
import sys
import tempfile


# Read the C++ template without importing the builder, which would build the board.
builder = Path(__file__).with_name("build-opd2404-22G100-board.py")
calls = (n for n in ast.walk(ast.parse(builder.read_text())) if isinstance(n, ast.Call))
support, = (ast.literal_eval(call.args[0]) for call in calls
            if isinstance(call.func, ast.Attribute) and call.func.attr == "write_text"
            and isinstance(call.func.value, ast.Name) and call.func.value.id == "cai_support")
start = support.index('extern "C" bool native_adreno_fences_detail(')
decl = support[start:support.index(";", start) + 1]
if "weak_import" not in decl:
    raise ValueError("Adreno queries must be optional at link time")
if sys.platform != "darwin":
    decl = decl.replace("weak_import", "weak")
start = support.index("uint32_t opd2404_fence_queries[4];")
adapter = support[start:support.index("void opd2404_display_fence_wait(", start)]
display = (builder.parents[3] / "drivers/opd2404-src/NativeLegacyDisplay.cpp").read_text()
start = display.index("const bool known = hardware == 1;", display.index("bool gpuWrote("))
decision = display[start:display.index("padMarkReadyFence(request);", start)]

fixture = r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
""" + decl + """
extern "C" {
""" + adapter + r"""
}

static unsigned queries;
static uint32_t state, submitted, prefix;
#if PROVIDER
extern "C" bool native_adreno_fences_detail(uint32_t *a, uint32_t *b, uint32_t *detail) {
    assert(a && b && detail && a != b);
    ++queries;
    // A failed query can leave partial data. Only a valid snapshot may escape.
    *a = submitted;
    *b = prefix;
    detail[0] = 0xaa;
    detail[1] = 0xbb;
    detail[2] = state;
    return state == 2;
}
#endif

static unsigned calls, expected[4];
#if PROVIDER
// Exercise the actual gpuWrote decision with successive samples for one frame.
static void frame(uint32_t target) {
    uint32_t fenceTarget = 0;
    bool fenceCaptured = false;
    auto ready = [&](uint32_t status, uint32_t next, uint32_t done) {
        state = status;
        ::submitted = next;
        ::prefix = done;
        uint32_t submitted = 0, retired = 0;
        const int hardware = opd2404_frame_fences(&submitted, &retired);
        assert(hardware >= 0);
""" + decision + r"""
            return true;
        }
        return false;
    };
    assert(!ready(1, target, target));
    assert(!fenceCaptured);
    assert(!ready(2, target, target - 1));
    assert(fenceCaptured && fenceTarget == target);
    assert(!ready(3, target, target));
    assert(!ready(1, target, target));
    assert(!ready(2, target + 2, target - 1));
    assert(ready(2, target + 2, target));
    assert(fenceTarget == target);
}
#endif
static void sample(uint32_t detail, int status, uint32_t a, uint32_t b) {
    state = detail;
    submitted = a;
    prefix = b;
    for (unsigned mask = 0; mask < 4; ++mask) {
        constexpr uint32_t untouched = 0xa55a5aa5u;
        uint32_t x = untouched, y = untouched;
        int rc = opd2404_frame_fences(mask & 1 ? &x : nullptr, mask & 2 ? &y : nullptr);
        assert(rc == status);
        assert(x == ((mask & 1) ? (status == 1 ? a : 0) : untouched));
        assert(y == ((mask & 2) ? (status == 1 ? b : 0) : untouched));
        ++calls;
        assert(queries == (PROVIDER ? calls : 0));
        if (detail < 4) ++expected[detail];
        for (unsigned i = 0; i < 4; ++i)
            assert(opd2404_fence_queries[i] == expected[i]);
    }
}

int main() {
    sample(0, -1, 77, 76);  // no provider, or GPU not published yet
#if PROVIDER
    sample(2,  1, 0, 0);
    sample(2,  1, 100, 99); // valid, GPU not done yet
    sample(1,  0, 101, 99); // lock busy
    sample(2,  1, 101, 100);
    sample(3,  0, 102, 100); // read failed
    sample(2,  1, 0x80000001u, 0x7fffffffu);
    sample(2,  1, UINT32_MAX, UINT32_MAX);
    sample(2,  1, 0, UINT32_MAX);
    sample(2,  1, 1, 0);
    sample(UINT32_MAX, 0, 1, 1); // unknown detail cannot index the counters
    sample(0, -1, UINT32_MAX, 3);
#endif
    std::printf("PASS Adreno %s, %u queries, counters %u/%u/%u/%u\n",
                PROVIDER ? "linked" : "absent", calls,
                expected[0], expected[1], expected[2], expected[3]);
#if PROVIDER
    frame(100);
    frame(UINT32_MAX);
    frame(0);
    std::puts("PASS gpuWrote holds on busy/failure, waits for the captured target and handles wrap");
#endif
}
"""

with tempfile.TemporaryDirectory() as tmp:
    test = Path(tmp) / "test-fences"
    for linked in (0, 1):
        flags = []
        if not linked and sys.platform == "darwin":
            # Let dyld resolve this one weak import to NULL.
            flags.append("-Wl,-U,_native_adreno_fences_detail")
        subprocess.run(["clang++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                        f"-DPROVIDER={linked}", *flags, "-x", "c++", "-", "-o", test],
                       input=fixture, text=True, check=True, cwd=tmp)
        subprocess.run([test], check=True, cwd=tmp)
