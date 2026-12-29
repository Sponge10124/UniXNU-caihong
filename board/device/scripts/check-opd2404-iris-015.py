#!/usr/bin/env python3
"""Exercise staged 015 Iris initialization with isolated host pages and failure cases."""
from pathlib import Path
import re
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv) != 2:
    raise SystemExit("Run with assertions enabled and a staged build directory")
scripts = Path(__file__).resolve().parent
tree = Path(sys.argv[1]).resolve() / "work/tree"
stage = tree / "build/native-legacy-display/iris33"
kit = tree / "kits/ArmSmmu4K"
ref = scripts.parents[2] / "upstream/breezeczz-caihong/package"
fixture = (stage / "tests/mmu_host.c").read_text()
probe = (stage / "PadIrisVideoProbe.cpp").read_text()
sources = [kit / f[4:] if f.startswith("kit:") else stage / f
           for f in re.search(r'/\* sources: (.*?) \*/', fixture)[1].split()]
host = (scripts / "check-opd2404-iris-011.cpp").read_text()
tables = probe[probe.index("struct TablePages {"):probe.index("struct Video {")]
owner = probe[probe.index('extern "C" int opd_iris_root_owner('):probe.index("bool QcomIrisDeviceReady(")]

# Replace the telemetry sink with a fault injector. The walker, allocator,
# ownership checks and publishTable are all the ones compiled into the build.
test = host[:host.index('#include "tables.inc"')] + tables + r"""
#include <cerrno>
struct { TablePages tables; ArmSmmu4KLiveVisibility visibility; } v;
""" + owner + r"""
enum Failure { Good, Dirty, BeforeAudit, RejectPublish, AfterPublish, WrongOwner };
static Failure failure;
static int results[7];
static void *allocateHost(void *,size_t n) {return malloc(n);}
static void releaseHost(void *,void *p,size_t) {free(p);}
extern "C" void opd_iris_root_record(unsigned field,int value) {
    assert(field<7 && results[field]==-1);
    results[field]=value;
    auto &t=v.tables;
    if((field==6 && failure==Dirty) ||
       (field==0 && failure==BeforeAudit) ||
       (field==2 && failure==AfterPublish)) t.pages[0].mapping[511]=1;
    if(field==1 && failure==RejectPublish) t.pages[0].mapping+=512;
}
static void replay(Failure which,int prep,int audit,int pub,int status,int initial,int after,int owns) {
    failure=which;
    for(auto &value:results) value=-1;
    v={};
    nextPA=0x40000000;
    auto &t=v.tables;
    t.limit=1ull<<36;
    t.provider={&t,TablePages::allocate,TablePages::find,TablePages::overlaps};
    v.visibility={which==WrongOwner?nullptr:&t,publishTable};
    struct qcom_iris_mmu m{};
    const qcom_iris_mmu_memory memory={nullptr,allocateHost,releaseHost};
    const int rc=qcom_iris_mmu_prepare(&m,&memory,&t.provider,&v.visibility,36);
    assert(rc==(which==Good ? 0 : -EIO) && m.poisoned==(which!=Good));
    assert((int)m.last_status==status && !m.programmed);
    const int expected[]={prep,audit,pub,status,initial,after,owns};
    assert(!memcmp(expected,results,sizeof results));
    assert(allocated==1 && t.count==1 && t.owner==t.pages[0].memory);
    if(which==Good) {
        auto *p=t.pages[0].mapping;
        auto pa=t.pages[0].physical;
        assert(opd_iris_root_owner(&t.provider,&v.visibility,pa,p));
        assert(!opd_iris_root_owner(&t.provider,&v.visibility,pa+4096,p));
        assert(!opd_iris_root_owner(&t.provider,&v.visibility,pa,p+512));
        auto alias=t.provider;
        assert(!opd_iris_root_owner(&alias,&v.visibility,pa,p));
    }
    t.owner->complete();
    t.owner->release();
    assert(!allocated);
}
int main(){
    replay(Good,0,0,0,0,0,0,1);
    replay(WrongOwner,-1,-1,-1,7,-1,-1,0);
    puts("PASS 015 Iris initial ownership, identical provider, physical and virtual mapping");
    replay(Dirty,7,-1,-1,7,1,1,1);
    replay(BeforeAudit,0,7,-1,7,0,1,1);
    replay(RejectPublish,0,0,1,8,0,0,1);
    replay(AfterPublish,0,0,0,7,0,1,1);
    puts("PASS 015 Iris root contamination, audit failure, publication rejection and readback refusal");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp)
    flags = ["-Oz", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
             "-I", stage, "-I", stage/"include", "-I", stage/"src", "-I", kit, "-I", ref]
    sp.run(["xcrun","--sdk","macosx","clang","-std=gnu11","-DOPD_IRIS_ROOT_TEST=1",
            *flags,"-c",*sources],cwd=path,check=True)
    (path/"root.cpp").write_text(test)
    sp.run(["xcrun","--sdk","macosx","clang++","-std=c++17",*flags,
            path/"root.cpp",*sorted(path.glob("*.o")),"-o",path/"root"],check=True)
    sp.run([path/"root"],check=True)
probe_obj = stage / "PadIrisVideoProbe.o"
assert b"cai-iris-root: prep=" in probe_obj.read_bytes()
symbols = sp.check_output(["nm","-gU",probe_obj])
imports = sp.check_output(["nm","-u",stage/"IrisMmu.o"])
for name in (b"_opd_iris_root_owner", b"_opd_iris_root_record"):
    assert name in symbols and name in imports, name
print("PASS 015 Iris diagnostics and ownership calls in the staged arm64e objects")
