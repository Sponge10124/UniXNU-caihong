#!/usr/bin/env python3
"""Check the staged Iris ABI and replay the actual board473 walker on host pages."""
from pathlib import Path
import re
import runpy
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv) != 2:
    raise SystemExit("Run with assertions enabled and a staged build directory")
scripts = Path(__file__).resolve().parent
tree = Path(sys.argv[1]).resolve() / "work/tree"
stage = tree / "build/native-legacy-display/iris33"
board = scripts.parent / "package/board473"
ref = scripts.parents[2] / "upstream/breezeczz-caihong/package"
generic = tree / "kits/ArmSmmu4K"
probe = (stage / "PadIrisVideoProbe.cpp").read_text()
fixture = (stage / "tests/mmu_host.c").read_text()
sources = [board / f[4:] if f.startswith("kit:") else stage / f
           for f in re.search(r'/\* sources: (.*?) \*/', fixture)[1].split()]
assert board / "ArmSmmu4KLive.c" in sources

# Inspect the kernel caller, not just the portable test binary. The board
# archive can live outside a staged build when its XNU tree is symlinked.
def check_object(obj):
    info = sp.check_output(["dwarfdump", "--debug-info", obj], text=True)
    typ = info.split('("ArmSmmu4KLiveResult")', 1)[1]
    origin = re.search(r'DW_AT_decl_file\s+\("([^"]+)"\)', typ)[1]
    size = re.search(r'DW_AT_byte_size\s+\((0x[0-9a-fA-F]+)\)', typ)[1]
    assert Path(origin).samefile(board / "ArmSmmu4KLive.h") and int(size,16) == 176, (origin, size)
    print("PASS 016", obj.name, "uses board473 ArmSmmu4KLiveResult, 176 bytes")

check_object(stage / "IrisMmu.o")
probe_obj = (stage / "PadIrisVideoProbe.o").read_bytes()
assert b"owner=%d live=%u" in probe_obj and b"unknown=%u last_unknown=%08x" in probe_obj
vt_obj = sp.check_output(["nm", "-g", stage / "VtHost.o"], text=True)
for name in ("vt_host_unknown", "vt_host_last_unknown"):
    assert re.search(r"^[0-9a-f]+ [SDB] _" + name + "$", vt_obj, re.M) and name.encode() in probe_obj
provider = tree / "build/adreno740/ArmSmmu4KLive.kit.o"
if not provider.exists():
    provider = (tree / "build/xnu").resolve().parent / "adreno740/ArmSmmu4KLive.kit.o"
if provider.exists():
    check_object(provider)

# Exercise the staged default request handler and status formatting with
# real wire headers. Do not emulate a working encoder for an unknown type.
vt = (stage / "kernel/VtHost.cpp").read_text()
dispatch = vt[vt.index("int vt_host_message("):]
default = dispatch[dispatch.rindex("    default:"):dispatch.rindex("    IOLockUnlock(c->lock);")]
decls = probe[probe.index("extern volatile uint32_t iris_media_stats"):probe.index("volatile int32_t opd2404_video_stats[")]
decls = decls.replace("extern ", "").replace(" __attribute__((weak_import))", "")
report = probe[probe.index("    if (&vt_paravirt_stage && &vt_host_sessions)"):probe.index("    return static_cast<unsigned>(n);")]
vt_replay = r"""
#include "kernel/VtWire.h"
#include <cassert>
#include <cstdio>
using namespace vtwire;
static int replies;
static void replyStatus(void *, const Header &, int err) {
    assert(err == -12900);
    ++replies;
}
""" + decls + r"""
static void unknownMessage(uint32_t type, unsigned flags) {
    uint8_t data[HeaderBytes]{};
    put32(data, HeaderBytes);
    put32(data + 4, cc("vtpv"));
    put32(data + 8, type);
    put32(data + 12, flags);
    Header h{};
    assert(header(data,sizeof data,h));
    void *c = nullptr;
    switch (h.type) {
""" + default + r"""
}
static void check(const char *expected, size_t size = 768) {
    char dst[768]{};
    int n = 192; // Prefix occupied by iris33-video.
    char opd2404_video_last_log[128]{}, opd2404_video_text[128]{};
    struct {struct {char version[128];} core;} v{};
    memset(opd2404_video_last_log,'x',127);
    memset(v.core.version,'y',127);
""" + report + r"""
    assert(n < size && n == 192 + strlen(dst+192));
    assert(strstr(dst+192,expected));
    if(size == 480) assert(n == 479 && dst[480] == 0);
    puts(dst+192);
}
int main() {
    check("unknown=0 last_unknown=00000000");
    unknownMessage(cc("ests"),FlagRequest);
    check("unknown=1 last_unknown=65737473");
    unknownMessage(cc("epti"),0);
    check("unknown=2 last_unknown=65707469");
    unknownMessage(cc("etil"),FlagRequest);
    check("unknown=3 last_unknown=6574696c",480);
    assert(replies == 2);
}
"""

tables = probe[probe.index("struct DevicePage {"):probe.index("enum Stage {")]
tables += probe[probe.index("struct TablePages {"):probe.index("struct Video {")]
tables += """
struct { TablePages tables; ArmSmmu4KLiveVisibility visibility; } v;
static int results[7];
extern "C" void opd_iris_root_record(unsigned field, int value) {
    assert(field < 7 && results[field] == -1);
    results[field] = value;
}
"""
tables += probe[probe.index('extern "C" int opd_iris_root_owner('):probe.index('bool QcomIrisDeviceReady(')]
registers = fixture[fixture.index("#define MMIO "):fixture.index("/* An independent walk:")]
registers = registers.replace('return malloc(bytes);','assert(!restricted); return malloc(bytes);')
host = (scripts / "check-opd2404-iris-011.cpp").read_text()

def replace(before, after):
    global host
    assert host.count(before) == 1
    host = host.replace(before, after)

# Keep the allocator, fixed maps and independent translation checks from 011.
# The actual shared walker can install 2 MiB L2 blocks in addition to L3 pages.
replace("TablePages pool{};", """v={};
    TablePages &pool=v.tables;
    for(int &r:results) r=-1;""")
replace("const ArmSmmu4KLiveVisibility visibility={&pool,publishTable};",
        "auto &visibility=v.visibility; visibility={&pool,publishTable};")
replace("assert(stage==2642);", """assert(stage==2642);
    const int expected[]={0,0,0,0,0,0,1};
    assert(!memcmp(expected,results,sizeof results));""")
replace("assert((entry&3)==3);", """if (shift==21 && (entry&3)==1)
            return (entry & 0x0000ffffffe00000ull) | (va & 0x1fffffu);
        assert((entry&3)==3);""")
replace("assert(!qcom_iris_mmu_unmap(&m,iova,uc.bytes));", """
    extern volatile uint32_t pad_smmu_large_stats[4];
    assert(pad_smmu_large_stats[0] && pad_smmu_large_stats[2]);
    assert(!qcom_iris_mmu_unmap(&m,iova,uc.bytes));
    assert(pad_smmu_large_stats[1]);""")

with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp)
    (path/"tables.inc").write_text(tables)
    (path/"registers.inc").write_text(registers)
    (path/"replay.cpp").write_text(host)
    flags = ["-g","-Oz","-fsanitize=address,undefined","-fno-sanitize-recover=all",
             "-DOPD_IRIS_ROOT_TEST=1","-DOPD_IRIS_BOARD_TEST=1",
             "-I",stage,"-I",stage/"include","-I",stage/"src","-I",ref]
    (path/"vt.cpp").write_text(vt_replay)
    sp.run(["xcrun","--sdk","macosx","clang++","-std=c++17",*flags,
            "-Wno-pointer-bool-conversion",path/"vt.cpp","-o",path/"vt"],check=True)
    lines = sp.check_output([path/"vt"],text=True).splitlines()
    summarize = runpy.run_path(str(scripts/"report-opd2404-22G100.py"))["summarize"]
    fields = summarize(lines)["last_driver_fields"]["iris33-vtpv"]
    assert fields["unknown"] == "3" and fields["last_unknown"] == "6574696c", fields
    print("PASS 016 unknown VT requests, FourCC, unchanged errors and short log buffer")
    cc = ["xcrun","--sdk","macosx","clang","-std=gnu11",*flags]
    # Verify the regression is caught at compile time. Never let the wider
    # provider write to a smaller object, including in the negative test.
    bad = sp.run([*cc,"-I",generic,"-fsyntax-only",stage/"src/IrisMmu.c"],
                 cwd=path, capture_output=True, text=True)
    assert bad.returncode and "l2_blocks_mapped" in bad.stderr, bad.stderr
    print("PASS 016 rejected the incompatible 015 caller header before link")
    sp.run([*cc,"-I",board,"-c",*sources],cwd=path,check=True)
    sp.run(["xcrun","--sdk","macosx","clang++","-std=c++17",*flags,"-I",board,
            path/"replay.cpp",*sorted(path.glob("*.o")),"-o",path/"replay"],check=True)
    sp.run([path/"replay"],check=True)
print("PASS 016 root publication and readback, board473 L2 blocks and L3 runs under ASan/UBSan")
