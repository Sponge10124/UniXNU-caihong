#!/usr/bin/env python3
"""Offline 016 EPSS ownership and governor window checks, no hardware access."""
from pathlib import Path
import re
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv)>2:
    raise SystemExit('Run with assertions and optionally a build directory')
root=Path(__file__).resolve().parents[3]
out=Path(sys.argv[1]).resolve() if len(sys.argv)==2 else None
board=out/'work/tree/build/native-legacy-display' if out else None
cpu=((board/'PadCpuFreq.cpp') if board else (root/'upstream/breezeczz-caihong/package/PadCpuFreq.cpp')).read_text()
gpu=(root/'drivers/opd2404-src/CaihongGpuProbe.cpp').read_text()

def section(text,begin,end):
    start=text.index(begin)
    return text[start:text.index(end,start+len(begin))]

def conditional_body(text, begin):
    """Retain nested version gates inside the surrounding 016 section."""
    start=text.index(begin)
    depth=0
    for match in re.finditer(r'^[ \t]*#[ \t]*(if|ifdef|ifndef|endif)\b',text[start:],re.M):
        if match[1]=='endif':
            if depth==0:
                return text[start:start+match.start()]
            depth-=1
        else:
            depth+=1
    raise ValueError(f'Unclosed 016 section containing {begin}')

window=conditional_body(cpu,'struct CpuWindow016 {')
func=conditional_body(cpu,'extern "C" bool opd2404_cpu_owns_epss_016')
guard=section(gpu,'    if (!opd2404_cpu_owns_epss_016()','\n#else')
old=section(gpu,'    if (!bootArg("cai-dvfs",0) || bootArg("opd2404-cpufreq",4)!=4) sm8650CpuFreqBoost();','\n#endif')
assert cpu.index('kernel_thread_start(governorThread') < cpu.index('__atomic_store_n(&gStage,3u,__ATOMIC_RELEASE)')
assert cpu.index('if (winNs >= 10000000000ull)') < cpu.index('gCpuWindow016.publish()') < cpu.index('winNs = 0;',cpu.index('gCpuWindow016.publish()'))
assert re.search(r'kDomainCpus\[kDomains\] = \{2, 2, 1, 3\};',cpu)
assert 'gDdr.votesOk' in window and 'gDdr.votesFail' in window
assert all(token not in func+window for token in ('wr32(', 'rd32(', 'IOLockLock(', 'sendCpuDdrVote('))

with tempfile.TemporaryDirectory() as tmp:
    binary=Path(tmp)/'cpu'
    sp.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-Wall','-Wextra','-Werror',
            '-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-x','c++','-','-o',binary],input=r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
static constexpr unsigned kDomains=4;
static volatile uint32_t gGovMeanMHz[]={786,1480,1880,1777};
static volatile uint32_t gThrottleBusy[]={4,10,15,21};
static volatile uint32_t gThrottleHits[]={0,2,3,4};
static volatile uint32_t gStage=0, gObsActiveGaming=0, gObsUiBoost=1, gObsDisplayHz=97;
// Build 027 publishes a separate cache-read line before the CPU snapshot.
[[maybe_unused]] static volatile uint32_t posterTicks027=5;
[[maybe_unused]] static unsigned opd2404_poster_reads027=8;
static struct {uint32_t votedKHz;} gL3{1747200u};
static struct {bool ready; unsigned count,curLevel,votesOk,votesFail;} gDdr{true,3,6,1024,1};
static char line[400];
#define IOLog(...) std::snprintf(line,sizeof line,__VA_ARGS__)
static unsigned mode, cai, writes;
static void sm8650CpuFreqBoost(){++writes;}
static unsigned bootArg(const char *name,unsigned fallback) {
    if(!strcmp(name,"opd2404-cpufreq"))return mode;
    if(!strcmp(name,"cai-dvfs"))return cai;
    return fallback;
}
""" + window + '\n' + func + '\nstatic void gpuBoost(){\n' + guard +
'\n}\nstatic void legacy(){\n' + old + r"""
}
int main(){
    for(mode=0;mode<=4;++mode) for(cai=0;cai<2;++cai) {
        for(unsigned stage=0;stage<=3;++stage) {
            __atomic_store_n(&gStage,stage,__ATOMIC_RELEASE);
            writes=0;legacy();const unsigned was=writes;
            writes=0;gpuBoost();
            assert(writes==(stage==3 ? 0:was));
            if(!cai && mode==4 && stage==3)assert(was==1 && writes==0);
        }
    }
    puts("PASS 016 exclusive dynamic CPU/L3 owner, legacy fallback and 015 duplicate-vote reproduction");
    opd2404_cpu_sample_016();
    assert(strstr(line,"win=0 ddr=0 paths=0 level=0 ok=0 fail=0"));
    gCpuWindow016.publish(); opd2404_cpu_sample_016();
    assert(!strcmp(line,"cai-cpu: stage=3 game=0 ui=1 latch=97 win=1 ddr=1 paths=3 level=6 ok=1024 fail=1 c0=786 c1=1480 c2=1880 c3=1777 l3=1747 busy=50 below=9\n"));
    gDdr.curLevel=7;
    gDdr.votesFail=2;
    gCpuWindow016.publish();
    opd2404_cpu_sample_016();
    assert(strstr(line,"win=2 ddr=1 paths=3 level=7 ok=1024 fail=2"));
    gCpuWindow016.sequence=5;
    line[0]=0;
    opd2404_cpu_sample_016();
    assert(!line[0]);
    puts("PASS 016 requested CPU MHz, L3 and DDR votes, low readings and skipped in-flight publication");
}
""",text=True,check=True)
    sp.run([binary],check=True)

if out:
    marker=b'cai-cpu: stage='
    assert marker in (out/'kernel.macho').read_bytes()
    assert marker in (board/'PadCpuFreq.o').read_bytes()
    for obj, symbol in [('PadCpuFreq.o',b'_opd2404_cpu_owns_epss_016'),
                        ('CaihongGpuProbe.o',b'_opd2404_cpu_owns_epss_016'),
                        ('CaihongGpuProbe.o',b'_opd2404_cpu_sample_016')]:
        assert symbol in (board/obj).read_bytes(),(obj,symbol)
    print('PASS 016 CPU owner gate, reporting call site, staged objects and kernel marker')
