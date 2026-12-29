#!/usr/bin/env python3
"""Replay the independent 039 board reporter, optionally check its linked kernel."""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Run with assertions and optionally a build directory")
root = Path(__file__).resolve().parents[3]
src = root / "drivers/opd2404-src"
board = (src / "BoardServices.cpp").read_text()
keys = (root / "board/device/package/CaihongButtons.cpp").read_text()
report = board[board.index("#if OPD_RUNTIME_039"):board.index("extern kmod_info_t")]
phase = keys[keys.index("#if OPD_RUNTIME_039"):keys.index('extern "C" void opd_buttons_watch_016')]
assert board.count("    opdStallReport039();") == 1
assert "void cai_board_status(){\n#if OPD_RUNTIME_039\n    opdStallReport039();" in board
assert "thread_wakeup" not in phase and "__atomic_load_n(&keyPhase" in phase

# Exercise the real phase accessor, driver reads, state transitions and log
# formatting. Only the hardware counters and IOLog are supplied by the host.
fixture = r"""
#include <cassert>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
static std::vector<std::string> rows;
static void IOLog(const char *format, ...) __attribute__((format(printf,1,2)));
static void IOLog(const char *format, ...) {
    char line[160];
    va_list ap;
    va_start(ap,format);
    int n=vsnprintf(line,sizeof line,format,ap);
    va_end(ap);
    assert(n>0 && n<int(sizeof line));
    rows.emplace_back(line);
}
static uint32_t keyPhase;
extern "C" {
volatile uint32_t armcpu_core_timer[8], armcpu_core_sgi[8], sheng_idle_enter[8];
volatile uint32_t opd_key_flow[7];
}
""" + phase + report + r"""
static void tick(uint32_t polls, uint32_t phase, unsigned window) {
    rows.clear();
    keyPhase=phase;
    opd_key_flow[0]=polls;
    for (unsigned i=0;i<8;++i) {
        armcpu_core_timer[i]+=i;          // includes an inactive core
        armcpu_core_sgi[i]+=8-i;
        sheng_idle_enter[i]+=i*3;
    }
    opdStallReport039();
    assert(opd_key_flow[0]==polls && keyPhase==phase);
    assert(rows.size()==(window ? 4u : 0u));
    if (window) {
        assert(rows[0]=="cai-stall39: windows="+std::to_string(window)+
               " polls="+std::to_string(polls)+" phase="+std::to_string(phase)+"\n");
        assert(rows[1]=="cai-stall39: timer=0/1/2/3/4/5/6/7\n");
        assert(rows[2]=="cai-stall39: ipi=8/7/6/5/4/3/2/1\n");
        assert(rows[3]=="cai-stall39: idle=0/3/6/9/12/15/18/21\n");
    }
}
int main() {
    tick(0,0,0); tick(0,0,0); tick(0,1,0);
    // 037 recovery replay. 19 identical observations mean 18 flat intervals.
    tick(57677,1,0); tick(59050,1,0);
    armcpu_core_timer[3]=UINT32_MAX-4; // first stable interval crosses UINT32_MAX
    tick(60339,1,0);
    for(unsigned n=1;n<=200;++n) {
        tick(60339,1,(n==1 || n==2 || n==4 || n==8 || n==16) ? n : 0);
    }
    tick(60340,1,0); tick(60340,2,1); tick(60340,3,2);
    tick(60340,0,0); tick(60340,0,0); tick(60340,4,0); tick(60340,4,1);
    tick(UINT32_MAX,1,0); tick(0,1,0); tick(1,1,0);
    puts("PASS 039 independent phase and 8-core deltas, 037 stall, quiet boot, cap, restart, rollover");
}
"""
with tempfile.TemporaryDirectory(prefix="stall039-") as tmp:
    binary = Path(tmp) / "stall"
    subprocess.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++17", "-O1", "-Wall",
                    "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    "-I", src, "-DOPD_RUNTIME_039=1", "-x", "c++", "-", "-o", binary],
                   input=fixture, text=True, check=True)
    subprocess.run([binary], check=True)

if len(sys.argv) == 2:
    out = Path(sys.argv[1])
    objs = out / "work/tree/build/native-legacy-display"
    marker = b"cai-stall39: windows=%u polls=%u phase=%u"
    for obj in [objs / "BoardServices.o", out / "kernel.macho"]:
        assert marker in obj.read_bytes(), obj

    def symbols(path):
        nm = subprocess.check_output(["nm", str(path)], text=True)
        return {name: kind for kind, name in re.findall(r"\b([A-Za-z]) (_\w+)$", nm, re.M)}

    phase_name = "_opd_key_phase039"
    assert symbols(objs / "CaihongButtons.o").get(phase_name) in ("S", "T")
    board_symbols = symbols(objs / "BoardServices.o")
    linked = symbols(out / "work/mach.development.bcm2837.unstripped")
    for name in [phase_name, "_armcpu_core_timer", "_armcpu_core_sgi", "_sheng_idle_enter", "_opd_key_flow"]:
        assert board_symbols.get(name) == "U", name
        assert name in linked and linked[name] != "U", name
    print("PASS 039 staged board, key accessor, per-core symbols and kernel log marker")
