#!/usr/bin/env python3
"""Replay a 027 panel export followed by another CA backdrop binding."""
import ast
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("usage: check-opd2404-display-028.py [build-dir]")
here = Path(__file__).resolve()
native = here.parents[3] / "metal/NativeMetal-fuxi"
objc = native / "objc/NativeAdrenoMetalV2"
mm = (objc / "NativeAdrenoMetalV2.mm").read_text()


def extract(start, end):
    assert mm.count(start) == 1, start
    offset = mm.index(start)
    return mm[offset:mm.index(end, offset)].replace("__unsafe_unretained ", "").replace(
        "->_desc.", "->_desc->")


# Share just the 027 test's type declarations. Compile the current encoder's
# classification, ownership, descriptor decision and map writes together.
fixture = ast.parse(here.with_name("check-opd2404-display-027.py").read_text())
code, = [ast.literal_eval(node.value) for node in fixture.body if isinstance(node, ast.Assign)
         and isinstance(node.targets[0], ast.Name) and node.targets[0].id == "code"]
code = code.replace(
    "unsigned _iosurfacePlane=0", "void *_gpuRotPhysSyncedBatch=nullptr; unsigned _iosurfacePlane=0")
code += r"""
#undef os_log
static char last[512];
#define os_log(target,...) snprintf(last,sizeof(last),__VA_ARGS__)
static std::atomic<unsigned> gNmCaiRejUninit{0};
"""
for begin in ("static inline BOOL nm_v2_u64_ranges_overlap(", "static bool opdCurrentWriter("):
    code += extract(begin, "\n}") + "\n}\n"
code += extract("struct CaiSampleMap {", "static_assert(sizeof(CaiSampleMap)")
code += extract("enum class OpdBackdrop027", "\n#endif")
code += r"""
#include <string>
using Why=OpdBlurReason028;
using Route=OpdBackdrop027;
void replay(unsigned sw,unsigned sh) {
    Surface panel;
    NMV2IoSurfaceRoot root{&panel};
    NMV2CommandBuffer cb, *_cmdBuf=&cb;
    Desc desc{sw,sh},target{sw/2,sh/2};
    NMV2Texture src{&desc,&panel,&root},dest{&target}, *tex=&src, *physRotRoot=&src;
    NMV2Texture *_colorAttachments[8]={&dest}, *_resolveAttachments[8]{};
    dest._res.gpu_va=0x30000000;
    src._gpuRotMode=3;
    src._framebufferOnly=true;
    src._gpuRotPhysW=sh; src._gpuRotPhysH=sw;
    src._bytesPerRow=(sw*4+63)&~63u;
    src._gpuRotPhysBpr=(sh*4+63)&~63u;
    cb._opdRotWrites.push_back({&src,root._opdRot.begin(),panel.seed,true});
    bool caiFsMap=true, hasRefl=true, usesArgbuf=false, texWritable=false, feedbackFs=false;
    auto bind=[&](unsigned _renderWidth, unsigned _renderHeight, Why why, bool turn) {
        CaiSampleMap caiFs{};
        unsigned t=3;
#if OPD_RUNTIME_027
"""
code += extract("const bool backdropSlot028 =", "                if (caiZeroCopyFs)")
code += r"""
        assert(why028==why && caiFs.any()==turn);
        if (why==Why::Direct || why==Why::Synced)
            assert(caiZeroCopyFs && backdrop==Route::Logical);
        else assert(backdrop==Route::Default);
    };
    auto reduce=[&](Why why) {
        bind(target.width,target.height,why,sw==2120 && why!=Why::Direct && why!=Why::Synced);
    };
    reduce(Why::Direct);
    src._gpuRotDirtyForPhys=false;
    reduce(Why::Clean);  // previous fallback turned an otherwise logical panel
    src._gpuRotPhysSyncedBatch=cb._batch;
    reduce(Why::Synced);
    assert(std::string(last).find("why=1 uv=0")!=std::string::npos);
    ++panel.seed; reduce(Why::Writer); --panel.seed;
    cb._opdRotWrites[0].stored=false; reduce(Why::Writer); cb._opdRotWrites[0].stored=true;
    src._borrowedGpuRotRes=false; reduce(Why::Clean); src._borrowedGpuRotRes=true;
    src._gpuRotPhysSyncedBatch=&dest; reduce(Why::Clean);
    src._gpuRotPhysSyncedBatch=cb._batch;
    dest._iosurface=&panel; reduce(Why::Storage); dest._iosurface=nullptr;
    if (sw==2120) {
        // 027 16:59:21 and 16:59:47/51. These cropped/icon reads stay on 020.
        for (auto sz : {Desc{64,512},Desc{58,59},Desc{145,145}}) {
            target=sz;
            bind(sz.width,sz.height,Why::Aspect,true);
        }
        target={sw/2,sh/2};
        hasRefl=false; reduce(Why::Reflection); hasRefl=true;
        usesArgbuf=true; reduce(Why::ArgumentBuffer); usesArgbuf=false;
        feedbackFs=true; bind(target.width,target.height,Why::Feedback,false); feedbackFs=false;
    }
    root._opdRot.begin(); reduce(Why::Writer);
    printf("PASS 028 %ux%u same-batch reductions, stale stores, epoch/seed and fallback UV\n",sw,sh);
}
int main(){replay(2120,3000); replay(3000,2120); replay(3000,1350);}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "display"
    subprocess.run(["xcrun","--sdk","macosx","clang++","-std=c++20","-O1","-Wall","-Wextra",
                    "-Werror","-Wno-unused-parameter","-DOPD_RUNTIME_027=1","-DOPD_RUNTIME_020=1",
                    "-fsanitize=address,undefined","-fno-sanitize-recover=all",
                    "-I",objc,"-I",native/"cpp/air-to-nir/include","-x","c++","-","-o",exe],
                   input=code,text=True,check=True)
    subprocess.run([exe],check=True)
if len(sys.argv)==2:
    image = Path(sys.argv[1])/"work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal"
    assert b"why=%u uv=%u fallback=%u logical=%u wide=%u" in image.read_bytes()
    print("PASS 028 staged renderer route counters")
