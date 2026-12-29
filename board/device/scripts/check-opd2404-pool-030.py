#!/usr/bin/env python3
"""Replay isolated pool policy against the actual Adreno GMEM encoder. No device."""
import ast
from pathlib import Path
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("usage: check-opd2404-pool-030.py [build-dir]")
here = Path(__file__).resolve()
root = next(p for p in here.parents if (p / "metal/NativeMetal-fuxi").is_dir())
metal = root / "metal/NativeMetal-fuxi"
pm4 = metal / "cpp/pm4-a740"
objc = metal / "objc/NativeAdrenoMetalV2"
scripts = root / "board/device/scripts"
src = (objc / "NativeAdrenoMetalV2.mm").read_text()

def part(start, end, text=src):
    i = text.index(start)
    return text[i:text.index(end,i)].replace("__unsafe_unretained ","").replace("->_desc.", "->_desc->")


def fn(begin):
    return part(begin, "\n}") + "\n}\n"


# Protect a new backing before publishing a texture. No LOAD action changes.
assert src.count("opdFilterPool030(poolEligible, desc, fmt,") == 2
assert src.count("if (watchPool030) opdPoolTag030(tex, poolEligible, gotBo);") == 2
for key in ("tiled.total_bo_bytes", "totalBytes"):
    site = src.index("opdFilterPool030(poolEligible, desc, fmt, "+key)
    stop = src.index("opdPoolTag030(tex, poolEligible, gotBo);",site)
    segment = src[site:stop]
    assert "BOOL gotBo = poolEligible && [st _popOwnedBoForKind" in segment
    assert "poolEpoch = poolEligible ? [st _currentOwnedBoPoolEpoch] : 0ULL;" in segment
    assert "nm_v2_resource_alloc_ex(" in segment
assert "if (gotBo && info.cpu_ptr && (!colorPrivRt || isSmallColorT63))" in src
assert "requireCpuPtr:!linPrivRt" in src
assert "requireCpuPtr:(!colorPrivRt || isSmallColorT63)" in src
assert "if (!skipPoolZero)" in src
assert "const BOOL needsGpuClear = gotBo && colorPrivRt && !isSmallColorT63;" in src
assert "if (ct && ct->_needsGpuClearOnFirstUse && !opdKeepFirst028" in src
assert "if (rp.colors[i].load_action == NM_LOAD_ACTION_LOAD)" in src
rust = (metal / "rust/native-metal-v2-ffi/src/lib.rs").read_text()
gate = part("pub extern \"C\" fn nm_v2_resource_try_retire_for_reuse(", "/// Re-describe", rust)
assert "entry.active_leases == 0" in gate and "g.poll_status_page_retire()" in gate
assert "mark_cpu_written" not in gate and "clear_texture" not in gate
registry = (metal / "rust/metal-plan/src/resource.rs").read_text()
redescribe = part("pub fn redescribe_live_for_reuse(", "pub fn create_heap_subresource(", registry)
assert "self.set_needs_ubwc_flag_init(token.id, false)" in redescribe
assert "entry.active_leases != 0" in redescribe and "entry.descriptor.layout = " in redescribe
assert "write_bytes" not in redescribe and "clear_texture" not in redescribe

fixture = ast.parse((scripts/"check-opd2404-frame-020.py").read_text())
code, = [ast.literal_eval(n.value) for n in fixture.body if isinstance(n,ast.Assign)
         and isinstance(n.targets[0],ast.Name) and n.targets[0].id=="code"]
code = code.replace("static bool nm_v2_is_cai_backboard() {return true;}",
    "static bool ca=true; static bool nm_v2_is_cai_backboard() {return ca;}")
code = code.replace("    Desc *_desc;", "    Desc *_desc; uint8_t _opdPoolOrigin030=0; bool _gpuReadOnly=false, _isCaiDisplayFramebuffer=false;")
code += r'''
#include <cstring>
using BOOL=bool;
constexpr bool YES=true,NO=false;
constexpr unsigned MTLStorageModeMemoryless=3;
using MTLTextureDescriptor = Desc;
static bool fb=false;
static unsigned rot=0;
static const char *proc="backboardd";
#define getprogname() proc
#define nm_v2_desc_framebuffer_only(d) fb
#define nm_v2_desc_rotation(d) rot
'''
code += fn("static inline bool opdArmFirstClear023(")
code += fn("static inline NMV2Texture *opdClearOwner017(")
code += part("static inline bool opdPanelFrame020(", "\n#endif")
code += fn("static bool opdPoolTarget030(").replace("d.", "d->")
code += "#define OPD_POOL_AUDIT_030 1\n" + fn("static bool opdFilterPool030(").replace(
    "opdFilterPool030(", "auditPool030(")
code += "#undef OPD_POOL_AUDIT_030\n"
code += fn("static bool opdFilterPool030(")
code += fn("static void opdPoolLog030(") + fn("static void opdPoolTag030(")
code += "template<class Color>\n"+fn("static inline bool opdKeepFirst028(")
code += "template<class Color>\n"+fn("static unsigned opdReuseClear027(")
code += r'''
static void begin(NMV2Texture *t,NmRenderPassBeginPayload &rp) {
    NMV2Texture *colorTextures[8]={t};
    unsigned derivedWidth=rp.render_width, derivedHeight=rp.render_height,
        activeColorCount=rp.color_count, passSampleCount=rp.sample_count, renderArrayLen=1;
    bool resolveMask=false,ssResolveCount=false,hasSepStencil=false,hasVisDesc=false;
    static std::atomic<unsigned> opdPreviews019{0};
'''
code += part("// GPU fast-clear newly-popped pooled >4 MiB", "// Portrait GPU-rotated IOSurface coherence:")
code += r'''
    auto &c=rp.colors[0];
    OpdFrame020 f;
    f.prepare(c,t,opdClearOwners[0],nullptr,derivedWidth,derivedHeight,true);
    opdReuseClear027(c,t,opdClearOwners[0],derivedWidth,derivedHeight,true);
    f.started(derivedWidth,derivedHeight);
    if(!opdKeepFirst028(c)) t->_needsGpuClearOnFirstUse=false;
}
'''
code += part("static unsigned replay(", "int main()", (scripts/"check-opd2404-artifacts-018.py").read_text())
code += r'''
int main(){
    for (Desc d : {Desc{3000,2120},Desc{2120,3000},Desc{3000,1350},Desc{1350,3000},
                   Desc{1500,1060},Desc{1060,1500},Desc{750,530},Desc{636,900}}) {
        NmA740Tiled63Layout t63{};
        assert(nm_a740_compute_tiled63_layout(d.width,d.height,NM_FMT_BGRA8_UNORM,1,1,&t63)==NM_EMIT_OK);
        for(unsigned layout : {NM_LAYOUT_TILED_6_3,NM_LAYOUT_LINEAR}) {
            bool tiled=layout==NM_LAYOUT_TILED_6_3;
            unsigned pitch=tiled ? t63.pixel_pitch : ((d.width+63)&~63u)*4;
            uint64_t bytes=tiled ? t63.total_bo_bytes : (pitch*((d.height+3)&~3u)+4095)&~4095u;
            assert(bytes<=32u*1024u*1024u);
            const bool big=bytes>(4u<<20);
            unsigned n=0;
            for(bool audit : {true,false}) {
                bool pool=true;
                bool watched=(audit?auditPool030:opdFilterPool030)(pool,&d,NM_FMT_BGRA8_UNORM,bytes);
                assert(watched==big && pool==(audit||!big));
                // A simulated retired exact-match BO. No earlier writes
                // are assumed until explicitly provided below.
                bool hit=pool;
                for(unsigned action : {NM_LOAD_ACTION_LOAD,NM_LOAD_ACTION_CLEAR,NM_LOAD_ACTION_DONT_CARE}){
                    NMV2Texture t{&d};
                    t._layout=layout;
                    t._bytesPerRow=pitch;
                    t._needsGpuClearOnFirstUse=opdArmFirstClear023(&t);
                    t._opdFirstFrame020=opdArmFrame020(&t);
                    if(watched) opdPoolTag030(&t,pool,hit);
                    assert(t._opdPoolOrigin030==(big?(audit?2:3):0));
                    NmRenderPassBeginPayload rp{};
                    rp.render_mode=NM_RENDER_MODE_GMEM;
                    rp.color_count=rp.sample_count=1;
                    auto &c=rp.colors[0];
                    c.va=t._res.gpu_va; c.layout=layout; c.pixel_format=t._nmPixelFormat;
                    c.width=rp.render_width=d.width;c.height=rp.render_height=d.height;
                    c.stride_bytes=pitch;c.size_bytes=c.array_pitch_bytes=bytes;
                    c.load_action=action;c.store_action=NM_STORE_ACTION_STORE;
                    begin(&t,rp);
                    if(action==NM_LOAD_ACTION_LOAD){
                        assert(c.load_action==NM_LOAD_ACTION_LOAD && !t._needsGpuClearOnFirstUse);
                        // A stale recycled BO has a different color than a
                        // freshly zeroed kernel allocation. PM4 LOAD retains it.
                        // Small T63 requires a CPU mapping and clears it.
                        // Simulate the unmapped linear branch too, including
                        // small textures deliberately outside this policy.
                        const unsigned prior=hit&&(big || !tiled) ? 0xff063051u : 0u;
                        n=replay(rp,prior);
                        assert(!prior || audit || (!big && !tiled));
                        // A preceding write to a newly created owner survives.
                        assert(replay(rp,0xffa3c442u)==n);
                    } else {
                        assert(c.load_action==NM_LOAD_ACTION_CLEAR);
                        replay(rp,0xff063051u);
                    }
                }
            }
            printf("PASS %ux%u %s %llu bytes %u PM4 tiles, policy=%s\n",d.width,d.height,
                   tiled?"T63":"linear",(unsigned long long)bytes,n,big?"fresh":"unchanged");
        }
    }
    Desc d;
    auto eligible=[&](unsigned fmt=NM_FMT_BGRA8_UNORM){return opdPoolTarget030(&d,fmt,26000000u);};
    assert(eligible());
    assert(!eligible(NM_FMT_RGBA16_FLOAT));
    assert(eligible(NM_FMT_BGRA8_UNORM_SRGB));
    d.usage=7; assert(!eligible()); d.usage=5;
    d.sampleCount=4; assert(!eligible()); d.sampleCount=1;
    d.arrayLength=2; assert(!eligible()); d.arrayLength=1;
    d.mipmapLevelCount=2; assert(!eligible()); d.mipmapLevelCount=1;
    d.storageMode=MTLStorageModeMemoryless; assert(!eligible()); d.storageMode=MTLStorageModePrivate;
    fb=true; assert(!eligible());fb=false;
    rot=3;assert(!eligible());rot=0;
    ca=false;proc="SpringBoard";assert(eligible());
    proc="ordinary";assert(!eligible());ca=true;
    bool disabled=false;assert(!opdFilterPool030(disabled,&d,NM_FMT_BGRA8_UNORM,26000000)&&!disabled);
    d.width--;assert(!eligible());
    puts("PASS filters, first LOAD, prior-write LOAD, explicit CLEAR and DontCare");
}
'''
with tempfile.TemporaryDirectory(prefix="opd-pool030-") as td:
    exe=Path(td)/"pool"
    sp.run(["xcrun","--sdk","macosx","clang++","-std=c++20","-O1",
            *(f"-DOPD_RUNTIME_{i:03}=1" for i in (17,18,19,20,23,27,28,30)),
            "-fsanitize=address,undefined","-fno-sanitize-recover=all",
            "-I",objc,"-I",metal/"schema/include","-I",pm4/"include",
            "-I",pm4/"third_party/mesa-registers/generated",
            *(pm4/"src"/f for f in ["ib_writer.cpp","gmem_a740.cpp","sysmem_3d.cpp","ubwc_a740.cpp"]),
            "-x","c++","-","-o",exe],text=True,input=code,check=True)
    sp.run([exe],check=True)
if len(sys.argv)==2:
    bundle=Path(sys.argv[1])/"work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal"
    assert b"nm-opd-pool30:" in bundle.read_bytes()
    print("PASS 030 staged pool trace")
