#!/usr/bin/env python3
"""Exercise the staged namei hooks and the CPU burst window without a tablet."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from unittest.mock import patch
from opd2404_poster019 import stage_lookup019

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("run with assertions and an optional build directory")
drivers = Path(__file__).resolve().parents[3] / "drivers/opd2404-src"
stub = r'''
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/types.h>
#include "OpdPosterBurst029.h"
#define __improbable(x) (x)
#define UIO_SEG_IS_USER_SPACE(x) (x)
#define os_atomic_inc_orig(p,o) ((*(p))++)
#define MAXPATHLEN 1024
#define MAXCOMLEN 16
#define LOOKUP 0
#define ERECYCLE 1024
#define NULLVP nullptr
static const char *process;
#define proc_selfname(out,n) snprintf(out,n,"%s",process)
char native_lookup_log[160][112];
struct Name {size_t ni_pathlen; bool ni_segflg; void *ni_vp;};
struct Component {char *cn_pnbuf; size_t cn_pnlen; unsigned cn_nameiop;};
static int result;
static int lookup(Name *) { return result; }
static int namei(Name *ndp, Component *cnp, bool changePath) {
    int error = 0;
    size_t resolve_prefix_len = 0;
    const unsigned resolve_flags = 1, RESOLVE_CHECKED = 1;
    if (error) goto vnode_recycled;
vnode_recycled:
    // error = copyinstr(
    assert((resolve_flags & RESOLVE_CHECKED) && (resolve_prefix_len == 0));
    // error = mac_vnode_check_lookup_preflight
    if (changePath) strcpy(cnp->cn_pnbuf, "symlink");
    for (;;) {
        if ((error = lookup(ndp))) {
            break;
        }
        if (changePath && error) goto continue_symlink;
        if (!error) {
			return 0;
		}

continue_symlink:
        break;
    }
	return error;
}

int
namei_compound_available(void) { return 0; }
'''
cases = r'''
static std::string run(const char *who, std::string path, unsigned op=0, int err=0,
                       bool user=true, bool deferred=false, bool mutate=false) {
    process=who;
    result=err;
    Name nd{path.size()+1,user,deferred ? nullptr : &nd};
    Component cn{path.data(),path.size()+1,op};
    assert(namei(&nd,&cn,mutate)==err);
    if (!mutate) assert(strlen(cn.cn_pnbuf)+1==nd.ni_pathlen);
    return cn.cn_pnbuf;
}
int main() {
    const std::string id="12345678-ABCD-1234-ABCD-0123456789AB";
    const auto dir="/var/mobile/Containers/Data/Application/"+id;
    const auto cache=dir+"/Library/Caches/MappedImageCache/PBFPosterSnapshotReservation global cache/";
    const auto stem="%2Fvar%2Fmobile%2FContainers%2FData%2FApplication%2F"+id+
        "%2Ftmp%2FPFTemporaryDirectory%2Fcom.apple.MercuryPoster%2Fconfigurations%2F"+id+
        "%2Fversions%2F0%2FSNAPSHOT_";
    const auto gallery=stem+"GALLERY_WITH_COMPLICATIONS-dC(b[{{0, 0}, {1060, 1500}}]-s[2.000000]-o[";
    auto end=std::string("]-ax[0]-s[0])-cP(")+std::string(64,'c')+").atx.cpbitmap";
    for (auto ui : {"1", "2"}) {
        auto leaf=gallery+"3]-ui["+ui+end;
        auto path=cache+leaf;
        const unsigned before=opd2404_poster_reads027;
        auto key=run("PosterBoard",path);
        assert(key.starts_with(cache+(ui[0]=='1'?"opd19-":"opd24-")));
        assert(run("SpringBoard",path)==key);
        assert(run("SBRendererService",path)==key);
        assert(run("PhotosPosterProvider",path)==key);
        assert(run("PosterBoard","/private"+path,0,0,true,true)=="/private"+key);
        assert(run("PosterBoard",cache+gallery+"1]-ui["+ui+end)!=key);
        assert(run("PosterBoard",dir+"/tmp/"+leaf+".X01234",1)==
               dir+"/tmp/"+key.substr(cache.size())+".X01234");
        assert(run("PosterBoard",path,1)==key);
        assert(run("PosterBoard",path,2,ENOENT)==key);
        assert(run("PosterBoard",path,3)==key);
        assert(run("PosterBoard",path,0,0,false)==path && run("Other",path)==path);
        assert(run("PosterBoard",leaf,0,ENOENT)==leaf);
        assert(run("PosterBoard",cache+stem+"EDITING_CONFIRMATION"+end)!=path);
        assert(opd2404_poster_reads027==before+3);
        run("PosterBoard",path,0,EACCES,true,false,true);
        run("PosterBoard",path,0,ENOENT,true,false,true);
        auto switcher=path.replace(path.find("GALLERY_"),26,"SWITCHER_UNLOCKED_FULLQUALITY");
        run("PosterBoard",switcher);
        assert(opd2404_poster_reads027==before+6);
    }
    const auto opaque=cache+gallery+"3]-ui[2"+end.substr(0,end.size()-9)+".unknown";
    const auto compact=run("PosterBoard",opaque);
    assert(compact.starts_with(cache+"opd24-") && compact.size()==189);
    assert(compact==run("PosterBoard",opaque,2));
    char shortbuf[12];
    memcpy(shortbuf,"/privatepriv",12);
    opd_snapshot_error028(shortbuf,sizeof(shortbuf),0,ENOENT);
    for (unsigned i=0;i<130;i++) {
        auto relative="private/var/mobile/Library/Wallpaper/secret";
        run("SBRendererService",relative,0,ENOENT);
        run("SBRendererService",relative,2,ENOENT);
        run("SBRendererService",relative,4,ENOENT);
        run("SBRendererService",relative,~0u,ENOENT);
    }
    run("PosterBoard",opaque,4,ENOENT);
    run("PosterBoard",opaque,~0u,ENOENT);
    // Prove the tail is work-gated and cannot outlive the observation period.
    constexpr unsigned dt=10000000u;
    OpdPosterBurst029 p;
    assert(!p.update(0,dt,true,false,50000,300,true,false,true));
    for (unsigned tick=1;tick<40;tick++)
        assert(!p.update(0,dt,true,false,50000,300,false,false,true));
    assert(!p.update(0,dt,true,false,50000,300,false,true,true));
    assert(!p.update(0,dt,true,false,50000,300,false,false,false));
    assert(!p.update(0,dt,true,false,50000,249,false,false,true));
    assert(p.update(0,dt,true,false,50000,250,false,false,true));
    assert(p.report && p.reason==p.Rotation && p.burst.remaining==80000000ull);
    for(unsigned t=44;t<=150;t++)
        assert(p.update(0,dt,true,false,50000,250,false,false,true)==(t<51));
    assert(!p.burst.previous && !p.poseLeft && p.counts[p.Rotation]==1);
    // A second distinct rotation may request another tail, capped by its
    // remaining observation time even if the CPU has been busy throughout.
    assert(!p.update(0,dt,true,false,50000,800,true,false,true));
    for(unsigned t=1;t<128;t++) assert(!p.update(0,dt,true,false,50000,800,false,true,true));
    assert(p.update(0,dt,true,false,50000,800,false,false,true));
    assert(p.burst.remaining==20000000ull && p.counts[p.Rotation]==2);
    assert(p.update(0,dt,true,false,50000,800,false,false,true));
    assert(!p.update(0,dt,true,false,50000,800,false,false,true));
    for (unsigned why=0;why<6;why++) {
        OpdPosterBurst029 q;
        assert(q.update(1,dt,true,false,50000,0,true,false,false));
        assert(q.reason==q.Read && q.report);
        assert(!q.update(2,why==4?0:why==5?100000001:dt,why!=0,why==1,
                         why==2?0:why==3?80000:50000,350,true,false,true));
        assert(q.reason==((why==2 || why==3)?q.Thermal:q.Unavailable));
        assert(!q.poseLeft && !q.burst.remaining && q.burst.cooldown);
        assert(!q.update(3,dt,true,false,50000,300,true,false,true) && q.reason==q.Cooldown);
    }
    OpdPosterBurst029 loop;
    unsigned ticks=0, notices=0;
    for(unsigned i=0;i<600;i++){
        ticks+=loop.update(i+1,dt,true,false,50000,400,true,false,true);
        notices+=loop.report;
    }
    assert(ticks==300 && notices==8 && loop.counts[loop.Cooldown]==300);
}
'''
with tempfile.TemporaryDirectory(prefix="opd-029-poster-") as tmp:
    d = Path(tmp)
    src, dst = d/"stub.cpp", d/"test.cpp"
    src.write_text(stub + cases)
    with patch.dict(os.environ, OPD_RUNTIME_027="1"):
        stage_lookup019(src, dst, runtime028=True, runtime029=True)
    subprocess.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++20", "-O1",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    "-I", drivers, dst, "-o", d/"test"], check=True)
    rows = subprocess.check_output([d/"test"], text=True).splitlines()
    for op in (0, 2):
        prefix = f"cai-poster28: client=4 kind=2 op={op} err=2 count="
        assert [s.removeprefix(prefix) for s in rows if s.startswith(prefix)] == ["1","2","128"]
    for key in ("client=2 kind=5 op=0", "group=1 tmp=0 bitmap=0 pose=3 op=0",
                "group=1 tmp=1 bitmap=1 pose=3 op=1", "group=2 tmp=0 bitmap=1 pose=3 op=0",
                "op=0 state=0 err=0", "op=0 state=1 err=0", "op=0 state=2 err=2",
                "op=0 state=3 err=13"):
        assert any(key in line for line in rows), key
    assert not any("/" in line or "secret" in line or "12345678" in line or "op=4" in line for line in rows)
    print("PASS 029 gallery/switcher keys, symlink outcomes, deferred lookup, rate limits, rotation and shared thermal budget")

if len(sys.argv) == 2:
    out = Path(sys.argv[1])
    board = out/"work/tree/build/native-legacy-display"
    assert (board/"OpdPosterBurst029.h").read_bytes() == (drivers/"OpdPosterBurst029.h").read_bytes()
    for artifact, marker in ((out/"work/vfs_lookup.o", b"cai-poster29: client="),
                             (board/"PadCpuFreq.o", b"cai-poster-sched29: reads=")):
        assert marker in artifact.read_bytes() and marker in (out/"kernel.macho").read_bytes()
    print("PASS 029 staged poster and governor markers linked")
