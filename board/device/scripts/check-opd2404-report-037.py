#!/usr/bin/env python3
"""Keep 036/037 empirical measurements scoped and omit event text."""
from pathlib import Path
import json, runpy
if not __debug__:
    raise SystemExit("assertions required")
summarize = runpy.run_path(str(Path(__file__).with_name("report-opd2404-22G100.py")))["summarize"]
lines = [
    "wifid(IO80211)[44] <Error>: Missing channel flags for scan channel (48)",
    "wifid(IO80211)[44] <Error>: Failed to add scan result to list (err=-3902, bssid=secretName)",
    "wifid(IO80211)[44] <Error>: Failed to add scan result to list (err=-3901, bssid=secretName)",
    "SpringBoard(CoreGraphics)[27] <Error>: CGContextGetCTM: invalid context 0x0",
    "Unrelated(CoreGraphics)[80] <Error>: CGContextGetCTM: invalid context 0x0",
    "kernel[0] cai-ddr37: win=5 peak_mean_pct=2/3/4/5 eligible=7 defer=3 rebound=2 secretName=123",
    "kernel[0] cai-awdl36: ba_confirmed=1 rescue_queue=7/6 rescue_complete=5/1",
    "backboardd(NativeAdrenoMetal)[123] nm-opd-render36: demotedClear=12 tries=8 hits=4 noColor=3",
    "SpringBoard[40] nm-opd-render36: demotedClear=4 tries=13 hits=2 noColor=1",
    "backboardd[123] nm-opd-damage37: states=121 panel=42 root=18 zero=1 single=1 passes=8 empty=3 fullBox=1",
    "unrelated[123] nm-opd-damage37: states=998",
    "kernel[0] deny(1) sysctl-read kern.opd_poster_pose036",
    "videocodecd[789] vt-poster036: fmt=4c303038 planes=1 mono=1 n=1",
    "PosterBoard[132] nm-opd-poster37: surface=3 label=0 pose=3 w=1000 turn=1 secretName=937",
    "PosterBoard[132] nm-opd-poster37: surface=0 label=0 pose=0 w=707 turn=0",
    "PosterBoard[132] nm-opd-poster36: ok=0 pose=0 w=707 turn=0",
]
result = summarize(lines)
d = result["last_driver_fields"]
assert d["cai-ddr37"] == dict(win="5", peak_mean_pct="2/3/4/5", eligible="7", defer="3", rebound="2")
assert d["cai-awdl36"]["rescue_complete"] == "5/1"
assert d["vt-poster036"]["mono"] == "1"
assert d["nm-opd-damage37-backboardd"]["states"] == "121"
assert d["nm-opd-render36-SpringBoard"]["hits"] == "2"
assert d["nm-opd-render36-backboardd"]["hits"] == "4"
assert d["nm-opd-poster37-3"]["turn"] == "1"
assert d["nm-opd-poster37-0"]["turn"] == "0"
assert d["nm-opd-poster36-0"]["ok"] == "0"
assert result["observed_line_counts"]["poster_pose_read_denied"] == 1
for name in ("wifi_scan_channel_flags_missing", "wifi_scan_rejected_3902", "sb_invalid_cg_context"):
    assert result["observed_line_counts"][name] == 1
assert "secretName" not in json.dumps(result) and "998" not in json.dumps(result)
print("PASS report 037 split client and pose counters, rejection, DDR, HEIF and AWDL")
