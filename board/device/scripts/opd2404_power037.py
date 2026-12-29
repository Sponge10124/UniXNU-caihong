"""Stage one-poll DDR downshift confirmation after the 036 power policy."""


def stage_power037(cf_s):
    if 'OpdPower037.h' in cf_s or '#include "OpdPower036.h"' not in cf_s:
        raise ValueError('037 expects one pass over a staged 036 CPU governor')

    def replace(old, new):
        nonlocal cf_s
        if cf_s.count(old) != 1:
            raise ValueError(f'037 expected one CPU governor hook for {old!r}')
        cf_s = cf_s.replace(old, new)

    replace('CpuDdrVoter gDdr = {};', 'CpuDdrVoter gDdr = {};\nOpdDdr037 ddr037;')
    replace('                if (wantDdr > gDdr.curLevel) {', '''                if (wantDdr >= gDdr.curLevel) ddr037.clear(wantDdr);
                if (wantDdr > gDdr.curLevel) {''')
    replace('                    if (opdDown036(downDdr, fastPoll ? 16u : 8u, dispAsleep && gDdr.curLevel > 3u)) {', '''                    const bool due037 = opdDown036(downDdr, fastPoll ? 16u : 8u, dispAsleep && gDdr.curLevel > 3u);
                    const bool quiet037 = !dispAsleep && !resumed && !coldBoot && !activeGaming &&
                        !uiDeadlineBoost && !touchDelta && !blTransition && !posterRotated && !posterActive &&
                        !framing && !displayLatchHz && !latchDelta && !submitDelta && !beforeMissDelta &&
                        !untilMissDelta && !fastPoll && ns && ns <= 20000000ull && gpuBusyPct < 5u &&
                        maxCpuTempMc > 0 && maxCpuTempMc < 80000 && maxPBusy < 500u &&
                        peak < 650u && busy[0] < 650u && ewmaBusy[0] < 650u;
                    if (ddr037.lower(due037, gDdr.curLevel, wantDdr, quiet037)) {''')

    # Publish with the existing 10-second seqlock. No live bus read or
    # governor-thread logging. Keep the legacy 016 standalone extractor valid.
    replace('struct CpuWindow016 {', '''struct CpuWindow016 {
#if OPD_RUNTIME_037
    uint32_t load037[kDomains], eligible037, deferred037, rebound037;
#endif''')
    replace('        __atomic_store_n(&below,low,__ATOMIC_RELAXED);', '''        __atomic_store_n(&below,low,__ATOMIC_RELAXED);
#if OPD_RUNTIME_037
        for (unsigned d=0; d<kDomains; ++d)
            __atomic_store_n(&load037[d],gGovMeanBusy[d],__ATOMIC_RELAXED);
        __atomic_store_n(&eligible037,ddr037.eligible,__ATOMIC_RELAXED);
        __atomic_store_n(&deferred037,ddr037.deferred,__ATOMIC_RELAXED);
        __atomic_store_n(&rebound037,ddr037.rebound,__ATOMIC_RELAXED);
#endif''')
    replace('    __atomic_thread_fence(__ATOMIC_ACQUIRE);\n    if (rd(w.sequence)!=seq) return;', r'''#if OPD_RUNTIME_037
    const unsigned q=rd(w.eligible037), hold=rd(w.deferred037), raised=rd(w.rebound037);
    const unsigned b0=rd(w.load037[0]), b1=rd(w.load037[1]), b2=rd(w.load037[2]), b3=rd(w.load037[3]);
#endif
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (rd(w.sequence)!=seq) return;
#if OPD_RUNTIME_037
    IOLog("cai-ddr37: win=%u peak_mean_pct=%u/%u/%u/%u eligible=%u defer=%u rebound=%u\n",
          seq/2,b0,b1,b2,b3,q,hold,raised);
#endif''')
    return '#include "OpdPower037.h"\n' + cf_s
