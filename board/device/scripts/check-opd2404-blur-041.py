#!/usr/bin/env python3
"""Replay CA backdrop ownership, descriptor choice and AIR turn on the host."""
import ast
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("usage: check-opd2404-blur-041.py [build-dir]")
script = Path(__file__).resolve()
repo = script.parents[3]
native = repo / "metal/NativeMetal-fuxi"
objc = native / "objc/NativeAdrenoMetalV2"
air = native / "cpp/air-to-nir"
mm = (objc / "NativeAdrenoMetalV2.mm").read_text()
nir = (air / "src/air_to_nir.cpp").read_text()


def span(start, end, text=mm):
    assert text.count(start) == 1, start
    pos = text.index(start)
    return (text[pos:text.index(end, pos)].replace("__unsafe_unretained ", "")
            .replace("->_desc.", "->_desc->").replace(" in cb->_pending", " : cb->_pending"))


def function(start):
    return span(start, "\n}") + "\n}\n"


# Keep the 027 mock types in one place. Expand them to model wrapper pointers,
# distinct resource generations and 038's per-command-buffer export tracking.
fixture = ast.parse(script.with_name("check-opd2404-display-027.py").read_text())
code, = [ast.literal_eval(node.value) for node in fixture.body if isinstance(node, ast.Assign)
         and isinstance(node.targets[0], ast.Name) and node.targets[0].id == "code"]
code = (code.replace("_parentTexture=false,", "")
        .replace("struct Res{uint64_t gpu_va,size_bytes;};", """
    NMV2Texture *_parentTexture=nullptr;
    struct Res{uint64_t gpu_va,size_bytes,token_id=1;unsigned token_generation=1;};""")
        .replace("struct NMV2CommandBuffer {", span("struct OpdTurnDamage038 {", "\n#endif") + """
struct NMV2CommandBuffer {
    std::vector<OpdTurnDamage038> _opdTurnDamage038;
    std::vector<NMV2Texture *> _pendingGpuRotPresentTextures;"""))
code += r"""
#include <cstring>
#include <string>
constexpr bool YES=true;
static unsigned IOSurfaceGetID(Surface *) {return 0;}
static std::atomic<unsigned> gNmCaiRejUninit{0};
static char last[512];
static std::vector<std::string> traces;
#undef os_log
#define os_log(target,...) do {snprintf(last,sizeof(last),__VA_ARGS__); traces.push_back(last);} while(0)
"""
code += span("#if OPD_RUNTIME_038\n// Lookups must not create entries",
             "static inline NMV2Texture *nm_v2_texture_gpu_rot_root(")
for start in ("static inline BOOL nm_v2_u64_ranges_overlap(",
              "static inline BOOL nm_v2_textures_share_iosurface(",
              "static bool opdCurrentWriter(", "static bool opdAliasMatch020(",
              "static NMV2Texture *opdAliasWriter020(", "static bool opdFeedback020("):
    code += function(start)
code += span("struct CaiSampleMap {", "#if OPD_RUNTIME_029\n// Match the coordinate")
code += span("#if OPD_RUNTIME_041\n// A cached panel", "\n#endif\n\n#if", mm)
code += r"""
using Route=OpdBackdrop027;
using Tex=NMV2Texture;
using CB=NMV2CommandBuffer;
struct Result {Route route; bool logical; CaiSampleMap mask;};
static Result sample(CB *_cmdBuf, Tex *tex, Tex *dst, unsigned t=3, bool texWritable=false,
                     bool hasRefl=true, bool usesArgbuf=false, Tex *resolve=nullptr) {
    const bool caiFsMap=nm_v2_is_cai_backboard();
    CaiSampleMap caiFs{};
    unsigned _renderWidth=dst->_desc->width, _renderHeight=dst->_desc->height;
    Tex *_colorAttachments[8]={dst}, *_resolveAttachments[8]={resolve};
    Tex *physRotRoot=tex;
    const bool feedbackFs=opdFeedback020(physRotRoot,_colorAttachments,_resolveAttachments);
#if OPD_RUNTIME_027
"""
code += span("const bool backdropSlot028 =", "                if (caiZeroCopyFs)")
code += r"""
    return {backdrop,caiZeroCopyFs,caiFs};
}

// Evaluate the production AIR pair and edge operations, with a small scalar
// NIR fixture. Preserve distinct defs for the wide and quarter select inputs.
enum class AirStage{Fragment,Compute};
struct PointerRef{unsigned metal_index;};
struct nir_def{float x,y;unsigned num_components=2,bit_size=32;};
struct IR {
    int b_{};
    struct {AirStage stage=AirStage::Fragment;} entry_;
    CaiSampleMap map{};
    nir_def values[32]{};
    unsigned used=0;
    nir_def *scalar(float x) {
        assert(used<32);
        values[used]={x,0,1}; return values+used++;
    }
    nir_def *nir_imm_int(int*,int x){return scalar(x);}
    nir_def *nir_imm_float(int*,float x){return scalar(x);}
    nir_def *nir_bcsel(int*,nir_def *b,nir_def *u,nir_def *v){return b->x?u:v;}
    nir_def *nir_channel(int*,nir_def *v,int i){return scalar(i?v->y:v->x);}
    nir_def *nir_fsub(int*,nir_def *a,nir_def *b){return scalar(a->x-b->x);}
    nir_def *nir_isub(int*,nir_def *a,nir_def *b){return scalar(int(a->x)-int(b->x));}
    nir_def *nir_vec2(int*,nir_def *x,nir_def *y) {
        assert(used<32);
        values[used]={x->x,y->x}; return values+used++;
    }
    nir_def *caiBit(unsigned word,unsigned bit) {
        assert(word<12);
        return scalar(((word<4?map.read[word]:map.pixel[word-4])>>(bit&31))&1u);
    }
"""
for fn in ("nir_def *caiTurnPair(", "nir_def *caiEdge027("):
    code += span(fn, "\n    }", nir) + "\n    }\n"
code += r"""
    nir_def xy(Result r, float x,float y,bool normalized=false) {
        used=0; map=r.mask;
        nir_def xy{x,y};
        auto edge=normalized?scalar(1.f):caiEdge027({3},false);
        return *caiTurnPair(caiBit(0,3),&xy,normalized,edge);
    }
};

void run(unsigned sw,unsigned sh,unsigned bpp) {
    Surface surface;
    NMV2IoSurfaceRoot root{&surface};
    CB cb;
    Desc in{sw,sh},target{sw/2,sh/2};
    Tex writer{&in,&surface,&root}, dest{&target};
    dest._res.gpu_va=0x30000000;
    dest._res.token_id=3;
    dest._bytesPerRow=(target.width*bpp+63)&~63u;
    writer._gpuRotMode=3;
    writer._framebufferOnly=true;
    writer._gpuRotPhysW=sh;
    writer._gpuRotPhysH=sw;
    writer._nmPixelFormat=bpp==8?NM_FMT_RGBA16_FLOAT:NM_FMT_BGRA8_UNORM;
    writer._gpuRotPhysBpr=(sh*bpp+63)&~63u;
    writer._bytesPerRow=opdLogicalPitch(sw,sh,bpp,writer._gpuRotPhysBpr,bpp==8);
    writer._gpuRotPhysRange.byteExtent=sw*writer._gpuRotPhysBpr;
    writer._gpuRotPhysView.token_id=2;
    cb._opdRotWrites.push_back({&writer,root._opdRot.begin(),surface.seed,true});
    nm_v2_gpu_rot_mark_dirty(&cb,&writer,0,0,sw,sh);
    Tex reader=writer;
    reader._gpuRotPhysView.token_id=7; // imports of the physical plane have separate descriptors
    Tex view=dest; view._parentTexture=&dest;view._res.token_id=8;
    IR ir{};
    auto reduction=[&](Tex *src,Tex *out) {
        Result r=sample(&cb,src,out);
        assert(r.route==Route::Logical && r.logical && !r.mask.any());
        auto uv=ir.xy(r,.125f,.75f,true);
        assert(uv.x==.125f && uv.y==.75f);
    };
    reduction(&writer,&dest);
    auto original=sample(&cb,&reader,&dest);
#if !OPD_RUNTIME_041
    assert(original.route==Route::Default);
    if(sw==2120) {
        assert(original.logical && original.mask.any());
        auto uv=ir.xy(original,.125f,.75f,true);
        assert(uv.x==.25f && uv.y==.125f);
    }
    reader._gpuRotLogicalInit=false;
    assert(!sample(&cb,&reader,&dest).logical);
    assert(sample(&cb,&writer,&view).route!=Route::Logical);
    nm_v2_gpu_rot_synced(&cb,&writer);
    reduction(&writer,&dest);
    assert(!sample(&cb,&reader,&dest).logical);
    return;
#else
    assert(original.route==Route::Logical && !original.mask.any());
    reduction(&writer,&view);
    reduction(&reader,&view);
    reader._gpuRotLogicalInit=false;
    reduction(&reader,&dest);
    reduction(&reader,&view);
    assert(!reader._gpuRotLogicalInit && !opdFindTurn038(&cb,&reader));
    assert(cb._opdTurnDamage038.size()==1 && nm_v2_gpu_rot_damage(&cb,&writer)->_gpuRotDirtyForPhys);
    auto reject=[&](){assert(sample(&cb,&reader,&dest).route==Route::Default);};
    auto noView=[&](){assert(sample(&cb,&writer,&view).route!=Route::Logical);};
    ++surface.seed; reject(); --surface.seed;
    ++root._opdRot.epoch; reject(); --root._opdRot.epoch;
    ++reader._res.token_generation; reject(); --reader._res.token_generation;
    ++reader._res.token_id; reject(); --reader._res.token_id;
    ++reader._res.gpu_va; reject(); --reader._res.gpu_va;
    ++reader._gpuRotPhysView.gpu_va; reject(); --reader._gpuRotPhysView.gpu_va;
    ++reader._gpuRotPhysRange.relOffset; reject(); --reader._gpuRotPhysRange.relOffset;
    --reader._gpuRotPhysRange.byteExtent; reject(); ++reader._gpuRotPhysRange.byteExtent;
    ++reader._gpuRotPhysBpr; reject(); --reader._gpuRotPhysBpr;
    ++reader._bytesPerRow; reject(); --reader._bytesPerRow;
    reader._gpuRotMode=1; reject(); reader._gpuRotMode=3;
    reader._borrowedGpuRotRes=false; reject(); reader._borrowedGpuRotRes=true;
    writer._gpuRotLogicalInit=false; reject(); writer._gpuRotLogicalInit=true;
    writer._borrowedGpuRotRes=false; reject(); writer._borrowedGpuRotRes=true;
    cb._opdRotWrites.push_back({&reader,root._opdRot.epoch,surface.seed,false});
    reject(); cb._opdRotWrites.pop_back();
    dest._iosurface=&surface; reject(); noView(); dest._iosurface=nullptr;
    ++view._baseMipLevel; noView(); --view._baseMipLevel;
    ++view._baseArrayLayer; noView(); --view._baseArrayLayer;
    ++view._res.gpu_va; noView(); --view._res.gpu_va;
    --view._res.size_bytes; noView(); ++view._res.size_bytes;
    ++view._bytesPerRow; noView(); --view._bytesPerRow;
    view._parentBuffer=true; noView(); view._parentBuffer=false;
    dest._framebufferOnly=true; noView(); dest._framebufferOnly=false;
    ++dest._bufferOffset; noView(); --dest._bufferOffset;
    backboard=false; reject(); backboard=true;
    assert(sample(&cb,&reader,&dest,4).route==Route::Default);
    assert(sample(&cb,&reader,&dest,3,true).route==Route::Default);
    assert(sample(&cb,&reader,&dest,3,false,false).route==Route::Default);
    assert(sample(&cb,&reader,&dest,3,false,true,true).route==Route::Default);
    assert(sample(&cb,&reader,&dest,3,false,true,false,&view).route==Route::Default);
    CB other; other._batch=cb._batch;
    assert(sample(&other,&reader,&dest).route==Route::Default);
    assert(other._opdTurnDamage038.empty());
    target={sw==2120?145u:sh,sw==2120?145u:170u}; // 038 backboardd icon and strip
    reject();
    auto scan=sample(&cb,&writer,&dest);
    assert(scan.route==(sw==2120?Route::Default:Route::Wide) && scan.logical && scan.mask.any());
    auto edge=ir.xy(scan,11,13);
    assert(edge.x==sw-14 && edge.y==11);
    target={sw/2,sh/2};
    nm_v2_gpu_rot_synced(&cb,&writer);
    reduction(&reader,&dest);
    reduction(&reader,&view);
    cb._batch=&other;
    reject();
    cb._batch=&cb;
    if (sw==2120) {
        target={263,371}; reduction(&reader,&view); // 037 observed rounded target
        target={264,370}; reduction(&reader,&dest);
    }
    reduction(&reader,&dest);
    assert(!reader._gpuRotLogicalInit && !opdFindTurn038(&cb,&reader));
#endif
}
int main() {
    for(unsigned bpp:{4u,8u}) {run(2120,3000,bpp); run(3000,2120,bpp); run(3000,1350,bpp);}
#if OPD_RUNTIME_041
    for(auto tag:{"alias=1 view=1 synced=0","alias=1 view=1 synced=1","alias=0 view=1 synced=0"}) {
        bool found=false;
        for(const auto &entry:traces) if(entry.find(tag)!=std::string::npos) found=true;
        assert(found);
    }
    puts("PASS 041 same-BO reductions before/after export, full-range views, isolation, AIR edge and strip controls");
#else
    puts("PASS 040 baseline reproduced wrapper-dependent extra turn and view rejection");
#endif
}
"""
work = repo / "build/investigate-041/blur"
work.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(dir=work) as td:
    for enabled in (0, 1):
        exe = Path(td) / f"blur-{enabled}"
        subprocess.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++20", "-O1", "-Wall",
                        "-Wextra", "-Werror", "-Wno-unused-parameter", "-fsanitize=address,undefined",
                        "-fno-sanitize-recover=all", "-I", objc, "-I", air / "include",
                        *(f"-DOPD_RUNTIME_{v:03d}=1" for v in (14, 16, 17, 20, 23, 27, 29, 33, 38)),
                        f"-DOPD_RUNTIME_041={enabled}", "-x", "c++", "-", "-o", exe],
                       input=code, text=True, check=True)
        subprocess.run([exe], check=True)
if len(sys.argv) == 2:
    staged = Path(sys.argv[1]) / "work/metal/out"
    image = (staged / "NativeAdrenoMetal.bundle/NativeAdrenoMetal").read_bytes()
    assert b"nm-opd-blur41: alias=%u view=%u synced=%u" in image
    for blob in (image, (staged / "libair_to_nir.a").read_bytes()):
        assert b"-ca-uv513-opd020-display027-shadow029" in blob
    print("PASS 041 staged backdrop path and AIR panel ABI")
