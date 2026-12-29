#!/usr/bin/env python3
"""Run OPD2404 008 startup checks against staged kernel sources, without USB."""
import pathlib, sys, tempfile, subprocess as sp, re, runpy

if not __debug__:
    raise SystemExit("Assertions required")
out = pathlib.Path(sys.argv[1]).resolve()
device = pathlib.Path(__file__).resolve().parents[1]
tree = out/'work/tree'
src = tree/'build/native-legacy-display/iris33'
kit = tree/'kits/ArmSmmu4K'
ref = device.parents[1]/'upstream/breezeczz-caihong/package'
probe = (src/'PadIrisVideoProbe.cpp').read_text()
assert (src/'OpdIrisStartup.h').read_bytes() == (device/'drivers/QcomIris/OpdIrisStartup.h').read_bytes()
assert 'waitForCoreClients() && startPlatform()' in probe
calls = ['qcom_iris_mmu_prepare(', 'qcom_iris_mmu_reserve_boot(', 'v.tables.boot.warm(',
         'PadPlatformGuard guard(PadPlatformResource::AppsSmmu)', 'sm8550_apps_smmu_pick(',
         'qcom_iris_mmu_program(', 'qcom_iris_mmu_map_fixed(', 'sm8550_apps_smmu_route(',
         'v.tables.boot.restricted = false']
offsets = [probe.index(s) for s in calls]
assert offsets == sorted(offsets)
restricted = probe[offsets[3]:offsets[-1]]
assert not any(s in restricted for s in ['IOSleep(', 'IOMalloc', 'IOBufferMemoryDescriptor', 'IOLog('])
assert 'if (self->boot.restricted) return self->boot.take(physical, mapping) ? 0 : 1;' in probe
print('PASS deferred video, staged preallocation and protected stream selection through route')

flags = ['-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all']
def run(*a):
    sp.run(['xcrun','--sdk','macosx',*a],check=True)
with tempfile.TemporaryDirectory() as td:
    tmp = pathlib.Path(td)
    harness = tmp/'gate.cpp'
    harness.write_text(r"""
#include "OpdIrisStartup.h"
#include <cassert>
int main() {
    using Gate=OpdIrisStartup;
    static_assert(Gate::Attempts*Gate::PollMs == 30000);
    Gate g;
    assert(Gate::missing(0,0,12,1,0)==15);
    for (int n=0;n<Gate::Attempts;n++) assert(!g.ready(Gate::missing(0,0,12,1,0)));
    assert(Gate::missing(-5,1,60,5,18)==Gate::Usb);
    assert(Gate::missing(12,0,60,5,18)==Gate::Usb);
    assert(Gate::missing(12,1,12,5,18)==Gate::Audio);
    assert(Gate::missing(12,1,60,1,18)==Gate::Rpc);
    assert(Gate::missing(12,1,60,5,17)==Gate::Wifi);
    assert(!g.ready(0) && !g.ready(1) && !g.ready(0));
    assert(g.ready(Gate::missing(12,1,60,5,18)));
    volatile uint64_t pages[2]={};
    uint64_t pa=0; volatile uint64_t *va=nullptr;
    OpdIrisBootTables pool;
    unsigned created=0;
    assert(!pool.take(&pa,&va));
    assert(pool.warm([&](uint64_t *p,volatile uint64_t **q) {
        *p=4096*(created+1); *q=&pages[created++]; return 0;
    }));
    assert(pool.restricted && created==2);
    assert(pool.take(&pa,&va) && pa==8192 && va==pages+1);
    assert(pool.take(&pa,&va) && pa==4096 && va==pages);
    assert(!pool.take(&pa,&va));
    for(int fail=0;fail<2;fail++) {
        OpdIrisBootTables err;
        int i=0;
        assert(!err.warm([&](uint64_t *,volatile uint64_t **) {return i++==fail;}));
        assert(!err.restricted);
    }
}
""")
    run('clang++','-std=c++17',*flags,'-I',src,harness,'-o',tmp/'gate')
    sp.run([tmp/'gate'],check=True)
    print('PASS four readiness gates, 007 stalled state, 005 recovery, timeout, transient readiness and page shortages')
    # Use the same register model and actual table code used by the driver.
    # Refuse all additional heap allocations after entering the bank setup.
    fixture = (src/'tests/mmu_host.c').read_text()
    fixture = fixture[:fixture.index('    assert(!qcom_iris_mmu_program(')]
    fixture = fixture.replace('static void *host_allocate', 'static int locked;\nstatic void *host_allocate')
    fixture = fixture.replace('return malloc(bytes);','assert(!locked); return malloc(bytes);')
    fixture += r"""
    assert(!qcom_iris_mmu_reserve_boot(&m));
    assert(!qcom_iris_mmu_reserve_boot(&m) && m.capacity>=3 && m.change_capacity);
    refuse_at=3; locked=1;
    assert(!qcom_iris_mmu_program(&m,&io,0,0x21,64));
    assert(qcom_iris_mmu_reserve_boot(&m)==-EINVAL);
    const uint32_t dev[3]={PadIrisTimer,PadIrisFence,PadIrisAon};
    const uint64_t pa[3]={0x17421000ull,0x00508000ull,0x0aae0000ull};
    for(unsigned i=0;i<3;i++) {
        assert(!qcom_iris_mmu_map_fixed(&m,dev[i],pa[i],4096,0,2));
        assert((walk(&m,dev[i]) & 0x0000fffffffff000ull)==pa[i]);
    }
    assert(m.count==3 && used==3 && !m.poisoned);
    locked=0;refuse_at=SIZE_MAX;
    const struct qcom_iris_segment b={0x80000000ull,3u<<20};
    uint32_t iova=0;
    assert(!qcom_iris_mmu_map(&m,&b,1,1u<<20,&iova));
    assert(walk(&m,iova) && walk(&m,iova+(3u<<20)-4096));
    assert(!qcom_iris_mmu_unmap(&m,iova,3u<<20));
    assert(!qcom_iris_mmu_disable(&m));
    qcom_iris_mmu_free(&m);
    return 0;
}
"""
    cfile=tmp/'fixed.c'
    cfile.write_text('#include "PadIrisHfi.h"\n'+fixture)
    sources=[kit/s[4:] if s.startswith('kit:') else src/s for s in re.search(r'/\* sources: (.*?) \*/',fixture)[1].split()]
    run('clang','-std=gnu11',*flags,'-I',src/'include','-I',src/'src','-I',kit,'-I',ref,*sources,cfile,'-o',tmp/'fixed')
    sp.run([tmp/'fixed'],check=True)
    print('PASS three fixed Iris register maps on a root and two child pages, no list growth, 3 MiB UC mapping and unmap')
report=runpy.run_path(str(device/'scripts/report-opd2404-22G100.py'))
sample=report['summarize'](['cai-video: OPD2404 iris33-video: phase=1 stage=1 err=-8 OPD2404 iris33-vtpv: stage=0 err=0',
                            'cai-iris-init: step=3 missing=1 usb=-5 started=0 irq=0 on=0 off=0 role=0'])
fields=sample['last_driver_fields']
assert fields['iris33-video']['stage']=='1' and fields['iris33-video']['err']=='-8'
assert fields['iris33-vtpv']['stage']=='0' and fields['cai-iris-init']['usb']=='-5'
print('PASS separate video and transport status, negative USB state')
assert b'cai-iris-init: step=' in sp.check_output(['mtype','-i',out/'payload.img','::/EFI/UniXNU/Payloads/kernel.macho'])
print('PASS startup telemetry in actual FAT kernel payload')
