"""Stage the OPD2404 governor on the generated, versioned CPU source."""


def stage_power036(src):
    def replace(old, new):
        nonlocal src
        if src.count(old) != 1:
            raise ValueError(f"036 expected one governor hook for {old!r}")
        src = src.replace(old, new)

    # Background compositing also produces submits while the panel is dark.
    # Consume counter deltas as usual, but don't carry this work across wake.
    replace("        const bool framing = t < frameEnd;", """        if (dispAsleep) {
            frameEnd = gameEnd = 0;
            subWinNs = sustainedHighGpuNs = sustainedGpuNs = coolGpuNs = 0;
            subWinCount = recent = 0;
            latchWinCount = displayLatchHz = 0;
            latchWinNs = 0;
            __atomic_store_n(&gObsDisplayHz, 0u, __ATOMIC_RELAXED);
        }
        const bool framing = t < frameEnd;""")
    replace("if (activeFraming || uiDeadlineBoost) {",
            """if ((activeFraming || uiDeadlineBoost) &&
                !opdUnused036(activeGaming, touchDelta, d, busy[d], effBusy, maxCpuTempMc, posterActive)) {""")
    # Don't let down-hold retain a vote above the current cap. Keep normal
    # hysteresis on ordinary dips, particularly at the start of a transition.
    replace("if (++down[d] >= downHold) {",
            "if (opdDown036(down[d], downHold, cur[d] > effCapIdx)) {")
    replace("if (++downL3 >= 6) {",
            "if (opdDown036(downL3, 6u, dispAsleep && gL3Levels.khz[curL3] > 1152000u)) {")
    replace("if (++downDdr >= (fastPoll ? 16u : 8u)) {",
            "if (opdDown036(downDdr, fastPoll ? 16u : 8u, dispAsleep && gDdr.curLevel > 3u)) {")
    # Reuse the existing throttled diagnostic rather than logging every tick.
    replace('game=%u dt=%llu\\n",', 'game=%u dt=%llu dmc=%d/%d/%d/%d\\n",')
    replace('(unsigned)activeGaming, (unsigned long long)ns);',
            '(unsigned)activeGaming, (unsigned long long)ns,\n'
            '                domTempMc[0], domTempMc[1], domTempMc[2], domTempMc[3]);')
    return '#include "OpdPower036.h"\n' + src
