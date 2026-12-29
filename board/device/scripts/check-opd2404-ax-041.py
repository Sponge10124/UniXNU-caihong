#!/usr/bin/env python3
"""Compare late subscription with the previous flat-boot policy, using production code."""
import ast
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit('Run with assertions and optionally a build directory')
here = Path(__file__).resolve().parent
src = here.parents[2] / 'drivers/opd2404-src'
tree = ast.parse((here/'check-opd2404-pose-038.py').read_text())
fixture = next(ast.literal_eval(n.value) for n in tree.body if isinstance(n,ast.Assign)
               and getattr(n.targets[0],'id',None)=='test')
startup = (src/'OpdStartup019.h').read_text()
test = fixture.split('int main(){')[0] + '#if OPD_RUNTIME_041\n' + startup[startup.index('static uint64_t opdStartupLoad019'):] + r"""
#endif
static void desktop(Desk &d) {
    d.pose.latched=3; d.flat(4000);
    assert(d.pose.delivered==5 && d.portrait==1);
    d.pose.latched=16; d.flat(100);
}
int main() {
    Desk a; desktop(a);
#if OPD_RUNTIME_041
    assert(a.pose.delivered==1 && a.portrait==2 && a.count.startupHold==1);
    a.pose.latched=100; a.flat(200);
    assert(a.portrait==3 && a.clear==1);
    a.pose.latched=239; a.flat(350);
    assert(a.count.startupRefresh==2 && a.portrait==4 && a.clear==2);
    a.pose.latched=322; a.flat(625);
    assert(a.pose.delivered==5 && a.portrait==4 && a.pose.flatBridgeEnded);
    Desk idle; desktop(idle);idle.flat(1400);assert(idle.portrait==2 && !idle.clear);
    Desk b;desktop(b); b.wake(); b.flat(400);
    assert(b.pose.delivered==5 && b.portrait==2 && !b.clear);
    Desk c;desktop(c);
    for(int i=0;i<12;i++) c.tick(false,-975,10);
    assert(c.pose.delivered==3);c.flat(800);
    assert(c.pose.delivered==5 && c.portrait==2);
    Desk down;desktop(down);
    for(int i=0;i<12;i++) down.tick(false,0,992);
    assert(down.pose.delivered==6 && down.pose.flatBridgeEnded);
    for (int fail : {0,2}) {
        Desk retry; desktop(retry);retry.fail=fail; ++retry.pose.latched;retry.flat(150);
        assert(retry.count.failed==1 && retry.clear==1 && retry.portrait==3);
        assert(!retry.pose.cleared && retry.count.startupRefresh==1);
    }
    Desk stale;desktop(stale);++stale.pose.latched;
    stale.pose.consume({0,stale.time+1,0,false},stale.time+5000,1000,false,0,stale.count,
                      [](unsigned char*,size_t){assert(false);return false;});
    assert(stale.count.stale==1 && !stale.clear);
    for(int reason=0;reason<5;reason++) {
        OpdRegistration041 r;
        assert(!r.sample(59999,60000,3,false,false,false));
        assert(r.sample(84000,60000,3,false,false,false));
        assert(!r.sample(reason==0?105000:86000,60000,reason==1?16:4,reason==2,reason==3,reason==4));
        assert(!r.sample(106000,60000,3,false,false,false) && r.closed);
    }
    assert(opdStartupLoad019(1,400,160,true,false,false,60000)==280);
    for(int t : {0,85000,91000}) assert(opdStartupLoad019(1,400,160,true,false,false,t)==160);
    assert(opdStartupLoad019(0,400,160,true,false,false,60000)==160);
    assert(opdStartupLoad019(1,400,160,true,true,false,60000)==160);
    puts("PASS 041 late subscriber, refresh cap, retry, real pose, wake, expiry and thermal gates");
#else
    assert(a.pose.delivered==5 && a.portrait==2);
    puts("PASS reproduced previous return to FaceUp before subscription");
#endif
}
"""
with tempfile.TemporaryDirectory(prefix='ax041-') as folder:
    for enabled in (0,1):
        exe=Path(folder)/f'ax{enabled}'
        subprocess.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I',src,'-include','initializer_list',
                        *(f'-DOPD_RUNTIME_{n}=1' for n in ('019','020','023','033','036','038')),
                        f'-DOPD_RUNTIME_041={enabled}','-x','c++','-','-o',exe],input=test,text=True,check=True)
        subprocess.run([exe],check=True)
if len(sys.argv)==2:
    out=Path(sys.argv[1])
    staged=out/'work/tree/build/native-legacy-display'
    for file in (out/'kernel.macho',staged/'hid-src/NativeHidInput.o'):
        assert b'cai-ax41: hold=%u refresh=%u' in file.read_bytes(),file
    assert 'coldBoot || lateRegistration041' in (staged/'PadCpuFreq.cpp').read_text()
    print('PASS 041 staged HID, CPU governor and kernel')
