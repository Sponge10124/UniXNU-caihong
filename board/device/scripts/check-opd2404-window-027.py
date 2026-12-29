#!/usr/bin/env python3
"""Replay 22G100 window requests offline and audit the staged window profile."""
import json
from pathlib import Path
import plistlib
import runpy
import subprocess
import sys
from uuid import UUID

if not __debug__ or len(sys.argv)>2:
    raise SystemExit("Run with assertions enabled and optionally a staged directory")
here = Path(__file__).resolve().parent
report = runpy.run_path(str(here / "report-opd2404-22G100.py"))
summarize = report["summarize"]
sb = "Dec 28 16:18:06.957777 SpringBoard[27] <Notice>: "
req = ("Executing request: <SBMainWorkspaceTransitionRequest: 0x1; eventLabel: "
       "WindowManagementStyleChangedTo{}; display: Main; source: WindowingSettingsChange>")
stage = ("_unpinSplitViewApplicationGestureRecognizer receiving touch (<private>): "
         "hit-tested to item container (<private>); isChamoisWindowingUIEnabled: YES; "
         "isSelectedAppLayoutOnStage: YES; isPointerTouch: NO;")
keyboard = "UIKeyboardVisualModeManager observedEnhancedWindowingModeEnabledDidChange 1"
# A preference read, keyboard observation and a retried workspace event
# can't independently establish window layout or a main-display request.
noise = [
    "SpringBoard(UIKitCore)[27] <Notice>: " + keyboard,
    "SpringBoard(CoreFoundation)[27] looked up value <private> for key SBChamoisWindowingEnabled",
    "Preferences[99] " + stage,
    "Preferences[99] quoted SpringBoard[27] " + stage,
    sb + stage.replace("LayoutOnStage: YES", "LayoutOnStage: NO"),
    sb + req.format("Chamois").replace("display: Main", "display: Other"),
    sb + req.format("Chamois").replace("Executing request:", "Interrupting transaction:"),
    sb + "Donate stage manager enabled: YES",
    sb + "Failed to log Stage Manager preferences with reason: CoreAnalytics sending failed.",
]
r = summarize(noise)
assert r["windowing"] == {"main_settings_requests_tail": [], "observations": {}}
assert r["observed_line_counts"]["keyboard_window_on"] == 1

# Redacted 026 sequence: two Chamois requests, two explicit SingleApp
# requests and four selected layouts; no second app can be inferred.
modes = ["Medusa", "Chamois", "SingleApp", "Chamois", "SingleApp"]
trace = [sb + req.format(modes[0]), sb + req.format(modes[1]), sb + stage,
         sb + req.format(modes[2]), sb + req.format(modes[3]), *([sb + stage] * 3),
         sb + "Preventing the switcher resize gesture because there isn't a side app.",
         sb + "Preventing the switcher live resize touch gesture because didn't hit test.",
         sb + "Preventing the right floating app present gesture because: chamois is enabled.",
         sb + req.format(modes[4])]
outcome = summarize(trace, windows_only=True)
assert outcome == summarize(trace)["windowing"]
assert outcome["main_settings_requests_tail"] == modes
assert outcome["observations"] == dict(settings_requests=5, selected_on_stage=4,
    on_stage_non_pointer=4, resize_no_side_app=1, resize_missed=1, slide_over_excluded_by_stage=1)
pair = "<SBAppLayout: 0x2; primary: com.test.one:default; secondary: com.test.two:default; environment: main>"
lines = [sb + pair, sb + pair.replace("two", "one"), sb + pair.replace("main", "other")]
paired = summarize(lines, windows_only=True)
assert paired["observations"] == {"two_app_layout_mentions": 1}
assert "com.test" not in json.dumps(paired)

ident = UUID(int=27)
rows = [json.dumps(dict(bootUUID=str(UUID(int=n)), timestamp="t", eventMessage=msg, processID=27,
                        processImagePath="/SpringBoard")) for n,msg in
        ((27,req.format("Chamois")), (26,req.format("SingleApp")), (27,stage))]
filtered = summarize(report["boot_lines"](rows, ident), windows_only=True)
assert filtered["main_settings_requests_tail"] == ["Chamois"]
assert filtered["observations"]["selected_on_stage"] == 1
print("PASS 027 window requests, stage selection, gesture rejection and layout evidence")

if len(sys.argv) == 2:
    from opd2404_product import walk

    out = Path(sys.argv[1]).resolve()
    def packed(suffix):
        return subprocess.check_output(["mtype","-i",out/"payload.img",
            "::/EFI/UniXNU/Payloads/kernel.macho." + suffix])
    nodes = dict(walk(packed("adt")))
    p = nodes["/product"][-1]
    chosen = nodes["/chosen"][-1]
    assert p["artwork-device-idiom"].rstrip(b"\0") == b"pad"
    assert int.from_bytes(p["medusa-overlay-app-capability"],"little") == 1
    assert all(p[k] == b"" for k in ("ui-pip","ui-overlay-app","ui-pinned-app","ui-floating-live-app"))
    assert "disable-chamois" not in p
    assert int.from_bytes(chosen["display-scale"],"little") == int.from_bytes(p["artwork-scale-factor"],"little") == 2
    assert int.from_bytes(chosen["display-rotation"],"little") == 270
    assert int.from_bytes(chosen["darwinboot-memory-size"],"little") == 0x130000000
    assert len([n for n in nodes if n.startswith("/cpus/cpu")]) == 8
    print("PASS 027 staged iPad window flags, scale, rotation and unchanged CPU/RAM allocation")

    addon = out / "gpuaddon.bin"
    assert packed("gpuaddon") == addon.read_bytes()
    reader = runpy.run_path(str(here.parents[2]/"upstream/UniXNU/scripts/addon-add-dir.py"))["read"]
    entries = reader(addon)
    names = [path.casefold() for path,_,_ in entries]
    assert len(names) == len(set(names)), "duplicate overlay path"
    assert not any(n.endswith("/com.apple.springboard.plist") or n=="com.apple.springboard.plist"
                   for n in names), "unexpected SpringBoard preferences in overlay"
    defaults = [plistlib.loads(body) for path,_,body in entries
                if path.endswith("SpringBoard.app/com.apple.springboard-cloud-users.defaults")]
    assert len(defaults) == 1
    for key in ("SBMedusaEnabled","SBUseSystemGestures"):
        assert defaults[0][key]["NSUserDefaultsDefaultValue"] is True
    assert not defaults[0].keys() & {"SBMedusaMultitaskingEnabled","SBChamoisWindowingEnabled",
                                      "SBForceMedusaAdoption","SBChamoisWindowingUI"}
    print("PASS 027 staged overlay with one SpringBoard default set and no user preference file")
