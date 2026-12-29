#!/usr/bin/env python3
"""Host-only Objective-C++ replay of the OPD2404 preview binding paths."""
from pathlib import Path
import runpy
import subprocess
import sys
from tempfile import TemporaryDirectory

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("usage: check-opd2404-preview-040.py [build-dir]")
scripts = Path(__file__).resolve().parent
objc = scripts.parents[2] / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2"
source = (objc / "NativeAdrenoMetalV2.mm").read_text()


def extract(start, stop):
    assert source.count(start) == 1, start
    pos = source.index(start)
    return source[pos:source.index(stop, pos)]


# Use the production FFI structs, draw-tail definition, caller gate, card
# predicates and binding logic. Stand in for the driver, locks and arena only.
body = extract("struct NMV2DrawTail {", "struct NMV2SingleSampleResolveCopy")
body += extract("static inline bool opdGallerySize030(",
                "static __attribute__((noinline)) void opdGalleryEvent030(")
body += extract("#if OPD_RUNTIME_037\n// Only a request attached",
                "@implementation NMV2RenderCommandEncoder\n")
gate = extract("#if OPD_RUNTIME_036\n    const bool posterBinding036 =",
               "    if (bnd.flags != 0u || bnd.extra_ubo_count > 0u) {")
assert "_vertexBuffersDirty = posterBinding036;" in source
assert "enc->_opdPending040 = {};" in source
# Replay the same clean-VB optimization gate as the real encoder.
rebind = extract("    const BOOL needVertexBuffers =", "    if (needVertexBuffers &&")
assert "opdRebind040(self,drawTail)" in "".join(rebind.split())
template = (scripts / "preview-040.mm.in").read_text()
program = template.replace("/*BODY*/", body).replace("/*GATE*/", gate)
with TemporaryDirectory() as tmp:
    exe = Path(tmp) / "preview"
    subprocess.run([
        "xcrun", "--sdk", "macosx", "clang++", "-std=c++20", "-O1", "-Wall", "-Wextra",
        "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
        "-fobjc-arc", "-x", "objective-c++", "-I", str(objc), "-",
        "-framework", "Foundation", "-o", str(exe),
    ], input=program, text=True, cwd=tmp, check=True)
    # The production gates cache getprogname(), so replay each in a new process.
    for process in ("PosterBoard", "backboardd", "Preferences"):
        exe = exe.rename(exe.with_name(process))
        subprocess.run([str(exe), process], cwd=tmp, check=True)

# Ensure independently sampled stages remain distinct in the host report.
summarize = runpy.run_path(str(scripts / "report-opd2404-22G100.py"))["summarize"]
lines = [
    f"backboardd[58] nm-opd-pair40: stage={k} w=534 h=377 n={k + 10} private=812"
    for k in range(1, 5)
]
fields = summarize(lines)["last_driver_fields"]
for k in range(1, 5):
    assert fields[f"nm-opd-pair40-{k}"] == {
        "stage": str(k), "w": "534", "h": "377", "n": str(k + 10)
    }
print("PASS 040 all four preview stages retained separately in the report")

if len(sys.argv) > 1:
    plugin = Path(sys.argv[1]) / "work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal"
    assert b"nm-opd-pair40:" in plugin.read_bytes()
    print("PASS 040 staged Metal plugin contains the paired preview marker")
