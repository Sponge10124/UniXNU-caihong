#!/usr/bin/env python3
"""Host verification for Build 025:
1. 22G100 AppSync sideloading fixes:
   - SpringBoard hooks FBSSignatureValidationService + FBSLegacySignatureValidationService
     + FBSApplicationTrustFacade (prevents brk #0 mismatch crash in 22G100 FrontBoardServices)
   - installd/helper preload libunixnu-ldid.dylib before entering Seatbelt sandbox
   - ldid synthesizes missing application-identifier entitlement for unsigned .app/.appex bundles
   - kernel appsync_trust_stats telemetry exposed on cai-appsync
2. Stage Manager / Chamois multitasking unlock:
   - SpringBoard and Preferences removed from vmm-hide (enables DeviceSupportsEnhancedMultitasking)
   - backboardd, locationd, assistivetouchd, PosterBoard, sharingd, wifip2pd remain in vmm-hide
3. Silky 250 Hz KTZ8866 smoothstep backlight fade (zero low-end cliff at level 135)
4. Live PadCpuFreq.cpp idle 19 Hz turbo-pin fix, cooler thermal curve, and touch/lock-wake boost
"""
from pathlib import Path
import re
import runpy
import subprocess
import sys
import tempfile
from unittest.mock import patch

if not __debug__ or len(sys.argv) != 2:
    raise SystemExit("usage: python3 check-opd2404-025.py <build-directory>")

out = Path(sys.argv[1]).resolve()
root = Path(__file__).resolve().parents[3]
scripts = Path(__file__).resolve().parent

# 1. Verify AppSync 22G100 binaries & kernel telemetry
appsync_dylib = (root / "build/appsync-22G100/lib/UniXNUAppSync.dylib").read_bytes()
for needle in (
    b"FBSSignatureValidationService",
    b"FBSLegacySignatureValidationService",
    b"FBSApplicationTrustFacade",
    b"signer preload warning",
    b"initial validation failed for",
):
    assert needle in appsync_dylib, f"missing in UniXNUAppSync.dylib: {needle!r}"

ldid_dylib = (root / "build/appsync-22G100/lib/libunixnu-ldid.dylib").read_bytes()
assert b"application-identifier" in ldid_dylib and b"0000000000." in ldid_dylib, \
    "missing application-identifier synthesis in libunixnu-ldid.dylib"

kernel = (out / "kernel.macho").read_bytes()
assert b"cai-appsync: lib=%d/%d exec=%d/%d helper=%d/%d sb=%d/%d tc=%u/%u/%#x" in kernel
assert b"[appsync-trust] registration failed %d (tc=%u/%u/%u)" in kernel

# 2. Verify Multitasking/Chamois vmm-hide policy in kernel.macho
m = re.search(rb"vmm-hide=([A-Za-z0-9.,_-]+)", kernel)
assert m, "missing vmm-hide in kernel.macho"
vmm_hide = set(m.group(1).decode().split(","))
assert "SpringBoard" not in vmm_hide and "Preferences" not in vmm_hide, f"Chamois blocked by vmm-hide: {vmm_hide}"
for keep in ("backboardd", "locationd", "assistivetouchd", "PosterBoard", "sharingd", "wifip2pd", "installd"):
    assert keep in vmm_hide, f"required process missing from vmm-hide: {keep}"

# 3. Replay Build 025 250 Hz KTZ8866 smoothstep backlight fade
fixture = scripts / "check-opd2404-sleep-017.py"
with patch.object(sys, "argv", [str(fixture), "."]):
    logic = runpy.run_path(str(fixture))["program"].split("int main() {", 1)[0]

logic += r"""
int main() {
    (void)&sliderToHardware; (void)&hardwareToSlider; (void)&caiMidpoint019;
    constexpr uint64_t ms = NSEC_PER_MSEC;
    assert(kStepMs == 4u && kLockWakeFadeMs025 == 260u);
    // Verify monotonic smoothstep across all 2047 levels with zero low-end cliff!
    for (unsigned initial = 1; initial <= 2047; ++initial) {
        unsigned prev = initial;
        for (unsigned elapsed = 0; elapsed <= 260; elapsed += 4) {
            unsigned hw = caiSleepStep(initial, ms * elapsed, ms * 260);
            assert(hw <= prev && (hw == 0) == (elapsed == 260));
            prev = hw;
        }
    }
    // Verify lock fade from 1919 -> 0 is silky (no jump > 48 codes in 4 ms, >= 60 ticks)
    PadBacklightService lockFade(1919);
    lockFade.set(0);
    assert(lockFade.period == 260 * ms && lockFade.timer.due == 1004);
    lockFade.advance(264);
    assert(lockFade.level == 0 && !lockFade.timer.due && writes.size() >= 60);
    unsigned maxStep = 0;
    unsigned prev = 1919;
    for (unsigned w : writes) {
        assert(w < prev);
        if (prev - w > maxStep) maxStep = prev - w;
        prev = w;
    }
    assert(maxStep <= 48);

    // Verify low-brightness fade 135 -> 0 has NO coarse cliff (max step <= 5 codes per 4 ms!)
    PadBacklightService lowFade(135);
    lowFade.set(0);
    lowFade.advance(264);
    assert(lowFade.level == 0 && !lowFade.timer.due && writes.size() >= 45);
    unsigned lowMax = 0;
    prev = 135;
    for (unsigned w : writes) {
        assert(w < prev);
        if (prev - w > lowMax) lowMax = prev - w;
        prev = w;
    }
    assert(lowMax <= 5);

    // Verify wake fade 0 -> 1400 smoothly ramps over 260 ms with >= 60 ticks
    PadBacklightService wakeFade(0);
    wakeFade.set(1400);
    assert(wakeFade.period == 260 * ms);
    wakeFade.advance(264);
    assert(wakeFade.level == 1400 && !wakeFade.timer.due && writes.size() >= 60);
    for (size_t i = 1; i < writes.size(); ++i) assert(writes[i] > writes[i - 1]);

    // Verify continuous 60 Hz CoreBrightness update interpolates smoothly across 4 x 4 ms ticks
    PadBacklightService cb60(1000);
    cb60.set(1000);
    cb60.advance(16);
    writes.clear();
    cb60.set(800);
    assert(cb60.level == 950 && cb60.period == 16 * ms && cb60.timer.due == 1020);
    cb60.advance(16);
    assert(cb60.level == 800 && !cb60.timer.due && writes.size() == 5);
    puts("PASS 025 silky 250Hz KTZ8866 smoothstep lock/wake/60Hz backlight interpolation");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "fade025"
    subprocess.run(
        ["xcrun", "--sdk", "macosx", "clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror",
         "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
         "-DOPD_RUNTIME_017=1", "-DOPD_RUNTIME_018=1", "-DOPD_RUNTIME_019=1", "-DOPD_RUNTIME_025=1",
         "-x", "c++", "-", "-o", exe],
        input=logic, text=True, check=True,
    )
    subprocess.run([exe], check=True)

# 4. Verify staged PadCpuFreq.cpp has Build 025 thermal/idle/touch governor updates
staged_cpu = (out / "work/tree/build/native-legacy-display/PadCpuFreq.cpp").read_text()
for needle in (
    "const bool activeFraming = framing && (displayLatchHz >= 45u || touchDelta || uiDeadlineBoost || maxPBusy >= 350u);",
    "const bool blTransition = (curBlEpoch025 != prevBlEpoch025);",
    "nanoseconds_to_absolutetime(380000000ull, &touchBoostHoldAbs);",
    "coldBoot && !touchDelta && !uiDeadlineBoost && !activeGaming && d > 0",
    "effTempMc >= 78000",
):
    assert needle in staged_cpu, f"missing Build 025 CPU governor fix in staged PadCpuFreq.cpp: {needle}"

print("PASS 025 AppSync 22G100, Chamois multitasking vmm-hide, 250Hz smoothstep backlight, and SM8650 thermal CPU governor")
