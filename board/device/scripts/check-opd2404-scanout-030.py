#!/usr/bin/env python3
"""Exercise scanout capability and fallback behavior on both board and legacy builds."""
from pathlib import Path
import runpy, subprocess, sys, tempfile
if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("usage: check-opd2404-scanout-030.py [build-dir]")
scripts = Path(__file__).resolve().parent
src = (scripts.parents[2]/"metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm").read_text()
fn = src[src.index("static inline int nm_v2_dpu_ubwc_scanout_mode("):src.index("static bool nm_v2_trace_dpu_ios()")]
pre = r"""
#include <atomic>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#undef TARGET_OS_IPHONE
#define TARGET_OS_IPHONE TEST_OS_IPHONE
using BOOL = bool;
constexpr BOOL YES=true, NO=false;
struct NmV2Device { int value; };
static unsigned calls, probes;
static uint64_t now=1;
static uint64_t nm_v2_uptime_ns(){ return now; }
static int nm_v2_device_dpu_ubwc_scanout_mode(NmV2Device *d){ ++calls; return d->value; }
[[maybe_unused]] static int sysctlbyname(const char* name,void* v,size_t* len,void*,int) {
    assert(*len==sizeof(int));
    ++probes;
    if (!strcmp(name,"hw.unixnu_dpu_ubwc_scanout")) { *len=0; return -1; }
    assert(!strcmp(name,"hw.opd2404_dpu_ubwc_scanout"));
    *static_cast<int*>(v)=2;
    return 0;
}
"""
post = r"""
int main(int n,char**) {
    NmV2Device d{1};
    if(n>1){
        setenv("NM_DISABLE_UBWC_SCANOUT","1",1);
        assert(nm_v2_dpu_ubwc_scanout_mode(&d)==0 && !calls && !probes);
        return 0;
    }
    unsetenv("NM_DISABLE_UBWC_SCANOUT");
    bool legacy = !OPD_RUNTIME_030 || !TARGET_OS_IPHONE;
    for(int v=-1;v<=3;v++){
        d.value=v; probes=calls=0;
        int expected=v==1 || v==2 ? v : legacy ? 2:0;
        unsigned n=(v==1||v==2||!legacy)?0u:2u;
        assert(nm_v2_dpu_ubwc_scanout_mode(&d)==expected && calls==1 && probes==n);
        now+=1999999999ull;
        d.value=1;
        assert(nm_v2_dpu_ubwc_scanout_mode(&d)==expected && calls==1 && probes==n);
        ++now;
    }
    calls=probes=0;
    assert(nm_v2_dpu_ubwc_scanout_mode(nullptr)==(legacy?2:0) && !calls && probes==(legacy?2:0));
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'probe'
    for board,iphone in ((1,1),(0,1),(1,0)):
        subprocess.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-Wall','-Werror',
                        f'-DOPD_RUNTIME_030={board}',f'-DTEST_OS_IPHONE={iphone}',
                        '-x','c++','-','-o',exe],input=pre+fn+post,text=True,check=True)
        subprocess.run([exe],check=True)
        subprocess.run([exe,'disable'],check=True)
print('PASS 030 board, legacy and host scanout queries, valid and invalid capabilities, expiry and disable')
summarize=runpy.run_path(str(scripts/'report-opd2404-22G100.py'))['summarize']
data=summarize(['nm-opd-pool30: origin=2 layout=1 size=3000x2120 action=1 n=2',
                'nm-opd-pool30: origin=2 layout=1 size=2120x3000 action=3 n=3',
                'cai-poster-sched29: reads=11 reason=2 count=1 peak=900 mc=84500 sleep=0 hz=120 game=0 dt=8300000'])['last_driver_fields']
assert data['nm-opd-pool30-2-1-1']['size']=='3000x2120'
assert data['nm-opd-pool30-2-1-3']['size']=='2120x3000'
assert data['cai-poster-sched29-2']['mc']=='84500'
print('PASS 030 pool and thermal log classes')
if len(sys.argv)==2:
    out=Path(sys.argv[1])
    m=(out/'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal').read_bytes()
    for key in (b'hw.opd2404_dpu_ubwc_scanout', b'hw.unixnu_dpu_ubwc_scanout'):
        assert key not in m
    assert b'NM_DISABLE_UBWC_SCANOUT' in m
    assert b'peak=%u mc=%d sleep=%u hz=%u game=%u dt=%llu' in (out/'kernel.macho').read_bytes()
    print('PASS 030 staged capabilities and bounded thermal telemetry')
