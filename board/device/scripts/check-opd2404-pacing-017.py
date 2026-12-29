#!/usr/bin/env python3
"""Exercise the actual A750 emitter on macOS and check the 017 pacing policy."""
from pathlib import Path
import os, runpy, sys, subprocess as sp, tempfile

if not __debug__ or len(sys.argv)>2:
    raise SystemExit("Run with assertions and optionally a staged image directory")
root = Path(__file__).resolve().parents[3]
mf = root/'metal/NativeMetal-fuxi'
m = mf/'objc/NativeAdrenoMetalV2'
pm4 = mf/'cpp/pm4-a740'
src = pm4/'src'
mm = (m/'NativeAdrenoMetalV2.mm').read_text()
assert mm.count('opdPosterPacer().enter()') == mm.count('opdPosterPacer().retire()') == 1
assert '![_queue _isOnSubmitQueue])' in mm and 'opdPosterThrottle(_diagLastRpW' in mm
test = (pm4/'tests/pm4_a740_test.cpp').read_text()
start = test.index('void test_gmem_scissor_union_clip_and_tile_culling()')
stop = test.index('    // 1. 3048x2032 dirty rect', start)
# Preserve the original encoder, resource planner, command and register decoder.
# On macOS only, allow the fixture to enter the backboardd path.
em = (src/'emitter.cpp').read_text()
a = em.index('static bool caiCompositor() {')
b = em.index('static bool caiPanelFormat',a)
em = em[:a]+'bool clipTestEnabled=false; static bool caiCompositor() { return true; }\n'+em[b:]
# Select a control by disabling only the added clip, preserving the normal
# A750 VSC and backboardd policy in both fixtures.
assert em.count('if (caiTarget && limits.chip_id == NM_ADRENO750_CHIP_ID &&') == 1
em=em.replace('if (caiTarget && limits.chip_id == NM_ADRENO750_CHIP_ID &&',
              'if (clipTestEnabled && caiTarget && limits.chip_id == NM_ADRENO750_CHIP_ID &&')
em += '\nextern "C" void clipTest(bool enabled){clipTestEnabled = enabled;}\n'
program = r"""
#include "OpdPosterPacer.h"
#include "OpdFrameState.h"
#include "pm4_a740/ib_writer.hpp"
#include "opd_tile_clip.hpp"
#include <thread>
#include <random>
extern "C" void clipTest(bool);
extern "C" void opd_read_clip_stats(uint64_t *);
""" + test[:stop] + r"""
    for (bool horizontal: {true,false}) {
        Cfg cfg{};
        cfg.w=horizontal ? 3000 : 2120;
        cfg.h=horizontal ? 2120 : 3000;
        cfg.steps={{Step::Scissor,3,5,57,19},draw,draw,
                   {Step::Scissor,cfg.w-43,cfg.h-22,43,22},draw,draw};
        NmA740GmemTilePlan plan{};
        desk_a750.vsc_bo_va = 0x00000001C0000000ULL;
        desk_a750.vsc_bo_bytes = NM_A750_VSC_MIN_BO_BYTES;
        clipTest(false);
        auto control=run(cfg,desk_a750,plan);
        clipTest(true);
        auto slice=run(cfg,desk_a750,plan);
        assert(control.tiles==plan.total_tiles && control.tiles>2);
        assert(slice.tiles==2 && slice.ops.size()==4);
        unsigned front=0, back=0;
        for (auto op:slice.ops) {
            if (!op.x0) {
                assert(op.y0==4 && op.x2==63 && op.y2==23);
                ++front;
            } else {
                assert(op.x0==((cfg.w-43)&~15u) && op.x2==plan.resolve_w_aligned-1);
                assert(op.y0==cfg.h-24 && op.y2==cfg.h-1);
                ++back;
            }
        }
        assert(front==2 && back==2);
        cfg.steps.push_back({Step::Scissor,0,0,cfg.w,cfg.h});
        cfg.steps.push_back(draw);
        auto full = run(cfg,desk_a750,plan);
        expect_full(full,plan);
        std::printf("PASS 017 A750 %ux%u, two disjoint changes: %u -> %u tiles, exact LOAD/STORE and full-frame fallback\n",
                    cfg.w,cfg.h,control.tiles,slice.tiles);
        // Every non-empty intersection must be covered, including the odd tail.
        std::mt19937 gen(517);
        for(unsigned i=0;i<500;++i) {
            nm::pm4::OpdTileClip clip;
            clip.begin(plan,cfg.w,cfg.h);
            assert(clip.enabled);
            for(unsigned j=0;j<35;++j) {
                uint32_t x=gen()%cfg.w, y=gen()%cfg.h;
                uint32_t r=x+1+gen()%(cfg.w-x), b=y+1+gen()%(cfg.h-y);
                clip.add(plan,x,y,r,b);
                for(uint32_t tx=x/plan.bin_w;tx<=(r-1)/plan.bin_w;++tx)
                for(uint32_t ty=y/plan.bin_h;ty<=(b-1)/plan.bin_h;++ty) {
                    const auto *a=clip.at(plan,tx,ty);
                    assert(a && !(a->x0%16 || a->y0%4 || a->x1%16 || a->y1%4));
                    assert(a->x0<=std::max(x,tx*plan.bin_w) && a->x1>=std::min(r,(tx+1)*plan.bin_w));
                    assert(a->y0<=std::max(y,ty*plan.bin_h) && a->y1>=std::min(b,(ty+1)*plan.bin_h));
                    assert(a->x1<=plan.resolve_w_aligned && a->y1<=plan.resolve_h_aligned);
                }
            }
        }
    }
    uint64_t c[4]; opd_read_clip_stats(c);
    assert(c[0]==2 && c[1]==4 && c[2] && c[3]);
}
} // anonymous namespace
int main() {
    // Exercise independent subranges with the fixed-pitch 32-row transpose.
    uint32_t splitCount=0;
    for(uint32_t hi=1;hi<=3000;++hi) for(uint32_t lo=0;lo<hi;lo+=13) {
        uint32_t x=1+(hi*41+lo*7)%2120;
        auto base=opdRegionGrid(3,0,lo,x,hi);
        auto rows=opdRows017(lo,lo+1)|opdRows017(hi-1,hi);
        assert(!opdTurnSplit017(base,opdRows017(lo,hi),3,lo,hi,x).saved);
        assert(!opdTurnSplit017(base,rows,1,lo,hi,x).saved);
        auto cut=opdTurnSplit017(base,rows,3,lo,hi,x);
        if(!cut.saved) continue;
        ++splitCount;
        assert(cut.saved>=1024 && cut.first.x==base.x && cut.last.x==base.x);
        assert(cut.first.row<=lo && cut.first.row+32*cut.first.y>lo);
        assert(cut.first.row+32*cut.first.y<=cut.last.row);
        assert(cut.last.row<hi && cut.last.row+32*cut.last.y>=hi);
        assert(cut.last.row+32*cut.last.y<=3000 && !(cut.last.row%8));
    }
    assert(splitCount>10000);
    auto g=opdRegionGrid(3,0,0,2120,3000);
    auto topBottom=opdRows017(0,52)|opdRows017(2940,3000);
    auto cut=opdTurnSplit017(g,topBottom,3,0,3000,2120);
    assert(!opdTurnSplit017(g,UINT64_MAX,3,0,3000,2120).saved);
    assert(!opdTurnSplit017(g,0,3,0,3000,2120).saved);
    assert(cut.saved>5600);
    std::printf("PASS 017 portrait transpose ranges, %u splits, top/bottom example 6298 -> %u groups, dense and unknown fallbacks\n",
                splitCount,6298-cut.saved);
    OpdViewTimes017 f{};
    assert(opdViewTimes017(1,1.001,1.003,1.009,f));
    assert(f.queueUs==1000 && f.submitUs==2000 && f.finishUs==6000 && f.late && !f.slow);
    assert(opdViewTimes017(1,1.01,1.011,1.017,f) && f.slow);
    assert(!opdViewTimes017(0,1,1,1,f) && !opdViewTimes017(1,1.2,1.1,1.3,f));
    assert(!opdViewTimes017(1,1,1.01,1,f) && !opdViewTimes017(1,1,1,11,f));
    using P=OpdPosterPacer;
    P::State s;
    P::Time t{};
    auto end=t+P::limit;
    assert(s.next(t,end)==t && s.push(t,end).depth==1);
    assert(s.next(t,end)==t+P::tick && s.next(t+P::tick,end)==t+P::tick);
    assert(!s.push(t+P::tick,end).timeout && s.next(t+P::tick,end)==end);
    assert(s.push(end,end).timeout && s.pending==3);
    s.pop();
    assert(s.next(end,end+P::limit)==end+P::limit);
    s.pop();s.pop();assert(s.pending==0);
    P p;
    assert(p.enter().depth==1);
    assert(p.enter().depth==2);
    auto third=p.enter();
    assert(third.timeout && third.depth==3);
    std::thread release([&]{p.retire();p.retire();p.retire();});
    release.join();
    assert(p.enter().depth==1);
    p.retire();
    std::puts("PASS 017 Mercury pacing, one tick overlap, deadline, timeout debt, worker retirement and reuse");
    test_gmem_scissor_union_clip_and_tile_culling();
}
"""
with tempfile.TemporaryDirectory() as tmp:
    path=Path(tmp)
    (path/'emitter.cpp').write_text(em)
    (path/'test.cpp').write_text(program)
    flags=['xcrun','--sdk','macosx','clang++','-std=c++20','-O1','-DOPD_RUNTIME_017=1','-fsanitize=undefined','-fno-sanitize-recover=all',
           '-I',mf/'schema/include','-I',pm4/'include','-isystem',pm4/'third_party/mesa-registers/generated',
           '-I',m,'-I',src]
    from concurrent.futures import ThreadPoolExecutor
    def compile_one(p):
        obj=path/(p.stem+'.o')
        sp.run([*flags,'-c',p,'-o',obj],check=True)
        return obj
    with ThreadPoolExecutor(max_workers=6) as pool:
        objs=list(pool.map(compile_one,[path/'emitter.cpp',path/'test.cpp',*(p for p in sorted(src.glob('*.cpp')) if p.name!='emitter.cpp')]))
    sp.run([*flags,*objs,'-o',path/'run'],check=True)
    sp.run([path/'run'],env={**os.environ,'NATIVE_METAL_PREFER_GMEM_1X':'0'},check=True)
summarize=runpy.run_path(str(Path(__file__).with_name('report-opd2404-22G100.py')))['summarize']
record=summarize(['kernel vt-tiles017: ests codec=68766331 size=512x512 rc=0',
                  'kernel vt-tiles017: epti prepare=1 rc=-12900',
                  'kernel vt-tiles017: ecti retired=3 rc=-12912',
                  'kernel cai-sleep17: from=135 fade=180 native=0 epoch=4',
                  'backboardd nm-opd-shape: w=2120 count=128 late=82',
                  'backboardd nm-opd-shape: w=3000 count=256 late=14',
                  'poster nm-opd-depth: count=192 pending=1 peak=3',
                 'backboardd nm-opd-tiles: passes=20 trimmed=12 empty=9 pixels=32768'])['last_driver_fields']
assert record['vt-tiles017-ests']['size']=='512x512' and record['vt-tiles017-ests']['rc']=='0'
assert record['vt-tiles017-epti']['rc']=='-12900' and record['vt-tiles017-ecti']['rc']=='-12912'
assert record['cai-sleep17']['fade']=='180'
assert record['nm-opd-shape-2120']['late']=='82' and record['nm-opd-shape-3000']['late']=='14'
assert record['nm-opd-depth']['peak']=='3' and record['nm-opd-tiles']['pixels']=='32768'
if len(sys.argv)==2:
    metal=(Path(sys.argv[1])/'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal').read_bytes()
    for marker in (b'nm-opd-depth:',b'nm-opd-tiles:',b'nm-opd-bands:',b'nm-opd-shape:'):
        assert marker in metal,marker
    print('PASS 017 pacing and tile counters linked in arm64e plugin')
