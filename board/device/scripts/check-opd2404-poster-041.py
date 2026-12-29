#!/usr/bin/env python3
"""Run real 040/041 namei stages and CPU governor against a synthetic poster lifecycle."""
import ast
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory
from unittest.mock import patch

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("run with assertions and optionally one build directory")
sys.dont_write_bytecode = True
from opd2404_poster019 import stage_lookup019

scripts = Path(__file__).resolve().parent
root = scripts.parents[2]
drivers = root / "drivers/opd2404-src"
scratch = root / "build/investigate-041/poster"
scratch.mkdir(mode=0o700, parents=True, exist_ok=True)
fixture = ast.parse((scripts / "check-opd2404-poster-029.py").read_text())
stub, = [ast.literal_eval(n.value) for n in fixture.body if isinstance(n, ast.Assign)
         and isinstance(n.targets[0], ast.Name) and n.targets[0].id == "stub"]

test = r'''
static const std::string ident = "12345678-ABCD-1234-ABCD-0123456789AB";
static const auto container = "/var/mobile/Containers/Data/Application/"+ident;
static const auto cache = container+"/Library/Caches/MappedImageCache/PBFPosterSnapshotReservation global cache/";
static const auto tmp = container+"/tmp/";
static std::string leaf(int ui=1, int pose=3, bool gallery=false) {
    return "%2Fvar%2Fmobile%2FContainers%2FData%2FApplication%2F"+ident+
        "%2Ftmp%2FPFTemporaryDirectory%2Fcom.apple.PhotosUIPrivate.PhotosPosterProvider%2Fconfigurations%2F"+ident+
        "%2Fversions%2F0%2FSNAPSHOT_"+(gallery ? "GALLERY_WITH_COMPLICATIONS" : "SWITCHER_UNLOCKED_FULLQUALITY")+
        "-dC(b[{{0, 0}, {1060, 1500}}]-s[2.000000]-o["+std::to_string(pose)+
        "]-ui["+std::to_string(ui)+"]-ax[0]-s[0])-cP("+std::string(64,'e')+").atx";
}
static std::string run(std::string path, unsigned op, int err=0, bool deferred=false,
                       const char *who="PosterBoard") {
    process=who;
    result=err;
    Name nd{path.size()+1,true,deferred ? nullptr : &nd};
    Component cn{path.data(),path.size()+1,op};
    int rc=namei(&nd,&cn,false);
    assert(rc==err && strlen(cn.cn_pnbuf)+1==nd.ni_pathlen);
    fprintf(stderr,"%d %zu %u %s\n",rc,nd.ni_pathlen,opd2404_poster_reads027,cn.cn_pnbuf);
    return cn.cn_pnbuf;
}
constexpr unsigned long long ms=1000000ull;
static bool tick(OpdPosterBurst029& b, unsigned peak=180, bool rendering=false,
                 bool ui=false, int temp=62000, bool awake=true, bool game=false,
                 unsigned long long dt=10*ms) {
    return b.update(opd2404_poster_reads027,dt,awake,game,temp,peak,false,ui,rendering);
}
static void probes() {
    // A batch of six LOOKUPs can add 1.44 s even for a single image.
    for(int i=0;i<2;i++) {
        run(cache+leaf()+".cpbitmap",0);
        run(cache+leaf()+".surface",0,ENOENT);
        run(cache+leaf()+".cpbitmap",0,ENOENT);
    }
}
static const auto dst=cache+leaf()+".cpbitmap";
static const auto src=tmp+leaf()+".cpbitmap.X12345";
static void start(){ run(src,1,0,true); }
static void finish(){ run(src,2);run(dst,3,0,true); }
static void reset() {
#if OPD_RUNTIME_041
    __atomic_store_n(&opd2404_poster_cycle041,0ull,__ATOMIC_RELAXED);
#endif
}

int main() {
    for (int ui : {1,2}) for(int pose : {1,2,3,4}) for(bool gallery : {true,false})
        for(auto ext : {".cpbitmap",".surface"}) {
            auto name=leaf(ui,pose,gallery)+ext;
            const auto path=cache+name, scratch=tmp+name+".A8xD50";
            auto key=run(path,0);
            assert(key.starts_with(cache) && key.size()<path.size());
            auto t=run(scratch,1,0,true);
            assert(t==tmp+key.substr(cache.size())+".A8xD50");
            assert(run(scratch,2)==t && run(path,3,0,true)==key);
            assert(run(path,0,0,false,"SpringBoard")==key);
            assert(run(path,0,ENOENT)==key && run(path,2,EACCES)==key);
        }

    // 038 22:28:36.692979 -> 37.058889 spent 365.910 ms between
    // temp CREATE and DELETE. A longer decode must keep the same vote.
    for(unsigned long long elapsed : {365910000ull, 750000000ull, 1100000000ull}) {
        OpdPosterBurst029 b;
        b.burst.previous=opd2404_poster_reads027;
        probes();start();
        assert(tick(b,180,false,false,62000,true,false,elapsed% (10*ms) ? elapsed%(10*ms) : 10*ms));
        for(unsigned t=0;t<elapsed/(10*ms);++t) assert(tick(b));
        finish();
        unsigned votes=0;
        for(int t=0;t<20;t++) {
            bool voted=tick(b);
            if(t<10) assert(voted);
            votes+=voted;
        }
        assert(votes==(OPD_RUNTIME_041 ? 10u : 20u));
        // No lost budget: any renewed demand is honored immediately.
        assert(tick(b,250));assert(tick(b,180,true));assert(tick(b,180,false,true));
        assert(b.burst.budget && b.burst.remaining && !b.burst.cooldown);
        assert(tick(b,130));
        for(int i=0;i<10;i++)tick(b);
        run(dst,0);
        assert(tick(b,120));
    }
    // Failed, stale, incomplete and overlapping work must not release.
    for(int kind=0;kind<9;kind++){
        reset();
        OpdPosterBurst029 b;
        b.burst.previous=opd2404_poster_reads027;
        probes();assert(tick(b));
        if(kind==0) run(src,1,EACCES);
        else if(kind==1) run(src,1,0,true,"SpringBoard");
        else start();
        if(kind==2)run(tmp+leaf()+".cpbitmap.Y67890",1,0,true);
        if(kind==3)run(dst,0);
        if(kind!=4)run(src,2);
        if(kind==2)run(tmp+leaf()+".cpbitmap.Y67890",2);
        if(kind==5)run(dst,3,ENOENT);
        else if(kind==6)run(cache+leaf(1,1)+".cpbitmap",3);
        else if(kind==7)run(cache+leaf(1,3,true)+".cpbitmap",3);
        else if(kind!=8)run(dst,3,0,true);
        for(int i=0;i<30;i++) assert(tick(b));
    }
    for(int mode=0; mode<4; ++mode) {
        reset();
        OpdPosterBurst029 b;
        b.burst.previous=opd2404_poster_reads027;
        probes();start();assert(tick(b));finish();
        for(int i=0;i<72;i++) {
            if(mode==0) assert(tick(b,250));
            if(mode==1) assert(tick(b,180,true));
            if(mode==2) assert(tick(b,180,false,true));
            if(mode==3) assert(tick(b,249,false,false,62000,true,false,40*ms) == (i<35));
        }
    }
    for(int mode=0;mode<5;mode++){
        reset();
        OpdPosterBurst029 b;
        b.burst.previous=opd2404_poster_reads027;
        probes();start();assert(tick(b,1000,false,false,91900));finish();
        assert(!tick(b,1000,true,false,mode==0?95000:mode==1?94600:mode==2?0:60000,
                     mode!=3,mode==4));
        assert(!b.burst.remaining && b.burst.cooldown);
    }
    OpdPosterBurst029 loop;
    loop.burst.previous=opd2404_poster_reads027;
    unsigned votes=0;
    for(int i=0;i<600;i++){
        run(dst,0);start();finish();
        votes+=tick(loop,650);
    }
    assert(votes==300);
}
'''

def replay(path, enabled):
    fixture = path/"fixture.cpp"
    generated = path/"test.cpp"
    exe = path/"replay"
    fixture.write_text(stub+test)
    with patch.dict(os.environ,OPD_RUNTIME_027="1",OPD_RUNTIME_036="1",OPD_RUNTIME_037="1",
                    OPD_RUNTIME_039="1",OPD_RUNTIME_041=str(enabled)):
        stage_lookup019(fixture,generated,runtime028=True,runtime029=True)
    assert ("opd_cycle041(" in generated.read_text()) == bool(enabled)
    subprocess.run(["xcrun","--sdk","macosx","clang++","-std=c++20","-O1",
                    "-fsanitize=address,undefined","-fno-sanitize-recover=all",
                    "-DOPD_RUNTIME_035=1","-DOPD_RUNTIME_036=1",f"-DOPD_RUNTIME_041={enabled}",
                    "-I",drivers,generated,"-o",exe],check=True)
    proc = subprocess.run([exe],capture_output=True,text=True)
    if proc.returncode:
        raise RuntimeError("poster replay failed: "+proc.stderr.splitlines()[-1][:240])
    assert all(re.fullmatch(r"cai-poster\d+: .+|cai-cache39: [a-z0-9= ]+",x)
               and "/" not in x for x in proc.stdout.splitlines())
    return proc.stderr,proc.stdout

with TemporaryDirectory(dir=scratch,prefix="host-") as testdir:
    before=replay(Path(testdir),0)
    after=replay(Path(testdir),1)
    assert before==after
    print("PASS 040/041 exact staged paths, lookup status, lengths, hints and diagnostics:",
          len(before[0].splitlines()),"namei calls each; ASan + UBSan")
    print("PASS 365.91/750/1100 ms open intervals preserved; synthetic post-target low load 20 -> 10 votes in 20 polls")
    print("PASS contention, stale and failed hints, hot/invalid TSENS, UI work, sleep, gaming and 300/600 continuous duty bound")

if len(sys.argv)==2:
    w=Path(sys.argv[1])/"work"
    cpu=w/"tree/build/native-legacy-display"
    assert (drivers/"OpdPosterBurst029.h").read_bytes()==(cpu/"OpdPosterBurst029.h").read_bytes()
    assert "opd_cycle041(tag, resolved, err);" in (w/"vfs_lookup.c").read_text()
    for obj,kind in ((w/"vfs_lookup.o",r"[BDS]"),(cpu/"PadCpuFreq.o","U")):
        names=subprocess.check_output(["xcrun","nm",obj],text=True)
        assert re.search(r"\b"+kind+r" _opd2404_poster_cycle041$",names,re.M),obj
    print("PASS 041 staged CPU and VFS cycle linkage")
