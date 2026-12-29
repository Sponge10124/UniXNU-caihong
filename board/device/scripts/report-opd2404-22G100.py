#!/usr/bin/env python3
"""Summarize matching lines of a saved OPD2404 log. No USB, no raw text output.

Pass one syslog or compact 'log show' export per argument. Counts refer to
the file, which may span several boots. Missing events do not prove success.
For a machine whose RTC has restarted, use --boot-id with a local 'log show
--style ndjson' export. Use - to stream it without saving a second archive.
Only numerical driver fields and timings for known processes are reported.
"""
import argparse
from collections import Counter, defaultdict, deque
import json
import math
from pathlib import Path
import re
from statistics import median
import sys
from uuid import UUID

events = {
    "brightness_number_exception": "NSCFNumber objectForKey:",
    "backboardd_abort": "com.apple.backboardd [",
    "springboard_exit_on_backboardd_respawn": "backboardd respawn reportType:",
    "wifi_900_einval": "APPLE80211_IOC_ASSOCIATE",
    "volume_db_set": "Set decibel volume value",
    "motion_hw_unknown": "hwType,0,formFactor,0",
    "motion_model_unrecognized": "unknown HW model",
    "product_id_invalid": "invalid product id",
    "display_indicator_abort": "Failed to create SILManager, aborting",
    "accelerometer_plugin_missing": "missing accel HID service plugin",
    "ax_springboard_lookup_failed": "failed lookup: name = com.apple.accessibility.AXSpringBoardServer,",
    "ax_springboard_server_started": "Starting server (",
    "airdrop_bonjour_error": "failed discovery",
    "airdrop_ask_sent": "Sending ASK request",
    "airdrop_ask_reply": "Got ASK response",
    "airdrop_discover_reply": "Got DISCOVER response",
    "ax_waiting_for_system": "Waiting on screen bounds and system app:",
    "ax_visuals_visible": "AST: orientation finished: visuals still hidden? 0",
    "ls_seed_finished": "posting LSNotificationDatabaseSeedingComplete",
    "image_hevc_unsupported": "CMPhotoCompressionSessionAddImage:",
    "ax_ready_timeout": "Timed out waiting for system app.",
    "ax_orientation_ambiguous": "displayManager has ambiguous orientation",
    "audio_format_failure": "failed: -10851",
    "audio_input_unroutable": "hasInput=YES, hasInputDevice=NO",
    "audio_device_add_failed": "Caught exception trying to add device",
    "audio_property_size_error": "561211770",
    "voice_record_failure": "failed to start recording error",
    "wallpaper_save_error": "failed to save wallpaper to file",
    "stitch_type_error": "MTLFunctionStitchingFunctionNode argument has unsupported node type",
    "ls_seed": "#LSDatabaseBuilder Seeding database",
    "ls_saved": "Saved system content database",
    "app_bad_executable": "service spawn failed: 85:",
    "app_model_policy_denied": "does not pass kernel-side policy for this model",
    "stage_manager_request": "WindowManagementStyleChangedToChamois",
    "split_view_request": "WindowManagementStyleChangedToMedusa",
    "settings_window_request": "source: WindowingSettingsChange",
    "settings_single_app_request": "WindowManagementStyleChangedToSingleApp",
    "main_display_chamois_preference": "windowingMode: Chamois",
    "main_display_medusa_preference": "windowingMode: Medusa",
    "stage_manager_preference_on": "Donate stage manager enabled: YES",
    "stage_manager_preference_off": "Donate stage manager enabled: NO",
    "keyboard_window_on": "observedEnhancedWindowingModeEnabledDidChange 1",
    "keyboard_window_off": "observedEnhancedWindowingModeEnabledDidChange 0",
    "single_app_request": "WindowManagementStyleChangedToSingleApp",
    "awdl_peer_posted": "Posted peer presence for ",
    "awdl_connection_timeout": "error Operation timed out",
    "awdl_network_down": "errno 50 (Network is down)",
    "awdl_control_ready": "cai-awdl: ready up=1",
    "awdl_control_failed": "cai-awdl: ready up=0",
    "orientation_accel_unavailable": "No accelerometer; not detecting orientation!",
    "poster_direct_slow": "nm-slow-cb: proc=MercuryPosterExtension",
    "media_driver_seen": "cai-video: OPD2404 iris33-video:",
    "usb_controller_ready": "usb: st=12 id=",
    "usb_repeater_failed": "usb: st=-6 id=",
    "sil_manager_failed": "Failed to create SILManager",
    "indicator_manifest_missing": "No manifest files found in /private/preboot/Cryptexes/ExclaveOS/System/ExclaveKit/System/Library/Frameworks/SILManagerComponent.framework/secureindicatorassets",
    "display_enable_request": "IOMFBDisplay::set_enabled=1",
    "backboardd_sigabrt": "sheng-exit: backboardd[",
    "mic_source_query_failure": "Error getting data size of property [ssrc/inpt/0]",
    "audio_route_unknown": "unable to return a valid iOS RoutingDatabase",
    "audio_profile_missing": "An acousticID was not found on this device",
    "audio_profile_2022": "Loading configuration file for acousticID=2022",
    "audio_product_107": "ProductID to int is: 107",
    "audio_override_107": "Defaults key ProductIDOverride was defined to 107",
    "audio_profile_rejected": "is not handled in IsAcousticIDHandled()",
    "audio_route_j98": "RoutingSettings_J98.cpp:",
    "ringtone_preview_category_missing": "Unable to locate category 'crnp'",
    "orientation_sent_to_springboard": "Sending orientation:",
    "key_state_delivered": "cai-keys: report=",
    "launchservices_cache_kept": "cai-ls: clean 22G100 cache retained",
    "photo_proxy_encode_failed": "Failed to write proxy image file:",
    "corevideo_platform_missing": "CoreVideo: Failed to read HardwarePlatform",
    "sb_invalid_cg_context": "invalid context",
    "wifi_scan_channel_flags_missing": "Missing channel flags for scan channel",
    "wifi_scan_rejected_3902": "Failed to add scan result to list (err=-3902,",
    "poster_pose_read_denied": "deny(1) sysctl-read kern.opd_poster_pose036",
    "poster_render_busy": "Poster scene is not ready: is in extended render session",
    "poster_snapshot_updated": "Snapshotted poster; didUpdate? YES",
    "poster_stage103_failed": "stage 103 failed: -12902",
    "wallpaper_rotation_requested": "Animating wallpaper orientation to ",
    "wallpaper_home_snapshot_failed": "[home] Existing snapshot failed to be read.",
    "wallpaper_lock_snapshot_failed": "[lock] Existing snapshot failed to be read.",
}
qualifiers = {
    "sb_invalid_cg_context": ("SpringBoard(CoreGraphics)[",),
    "wifi_scan_channel_flags_missing": ("wifid(IO80211)[",),
    "wifi_scan_rejected_3902": ("wifid(IO80211)[",),
    "audio_input_unroutable": ("audiomxd[",),
    "audio_device_add_failed": ("audiomxd[",),
    "audio_property_size_error": ("audiomxd[",),
    "display_indicator_abort": ("backboardd[",),
    "backboardd_sigabrt": ("status 0x6 ",),
    "backboardd_abort": ("exited due to SIGABRT",),
    "springboard_exit_on_backboardd_respawn": ("com.apple.SpringBoard [",),
    "wifi_900_einval": ("len[900] return 22",),
    "ax_springboard_server_started": ("com.apple.accessibility.AXSpringBoardServer",),
    "airdrop_bonjour_error": ("AirDropNW.Discovery.Bonjour",),
    "airdrop_ask_sent": ("sharingd",),
    "airdrop_ask_reply": ("sharingd",),
    "airdrop_discover_reply": ("sharingd",),
    "ax_waiting_for_system": ("assistivetouchd",),
    "ax_visuals_visible": ("assistivetouchd",),
    "ls_seed_finished": ("lsd",),
    "image_hevc_unsupported": ("-12782", "hvc1"),
    "app_bad_executable": ("launchd", "UIKitApplication:"),
    "app_model_policy_denied": ("AMFI:", ".app/"),
    "stage_manager_request": ("SpringBoard[", "Executing request:"),
    "split_view_request": ("SpringBoard[", "Executing request:"),
    "settings_window_request": ("SpringBoard[", "Executing request:"),
    "settings_single_app_request": ("SpringBoard[", "Executing request:", "source: WindowingSettingsChange"),
    "main_display_chamois_preference": ("SpringBoard[", "stack[Main] assertion preferences changed."),
    "main_display_medusa_preference": ("SpringBoard[", "stack[Main] assertion preferences changed."),
    "stage_manager_preference_on": ("SpringBoard[",),
    "stage_manager_preference_off": ("SpringBoard[",),
    "keyboard_window_on": ("SpringBoard[", "UIKeyboardVisualModeManager"),
    "keyboard_window_off": ("SpringBoard[", "UIKeyboardVisualModeManager"),
    "single_app_request": ("SpringBoard[", "Executing request:"),
    "awdl_peer_posted": ("wifip2pd", "awdl0"),
    "awdl_connection_timeout": ("sharingd", "awdl0", "flow:failed_connect"),
    "awdl_network_down": ("awdl0", "mDNSResponder"),
    "poster_direct_slow": ("direct=1",),
    "orientation_sent_to_springboard": ("backboardd", "SpringBoard."),
    "photo_proxy_encode_failed": ("proxy.heic",),
}
fields = {
    "cai-board": ("hz", "audio", "rpc", "bl", "hw"),
    "cai-usb-phy": ("map", "apid", "tuned", "reads", "errors", "status", "ok"),
    "cai-iris-init": ("step", "missing", "usb", "started", "irq", "on", "off", "role"),
    "cai-key-flow": ("state", "polls", "errors", "stable", "changes", "sink", "attempts", "ok", "rc"),
    "nm-opd-frame": ("reject", "reloads"),
    "nm-opd-turn": ("turns", "groups", "alias", "fallback"),
    "nm-opd-poster": ("admission",),
    "cai-pose": ("raw", "seeded", "changes", "rearm"),
    "cai-pose19": ("upright", "flat", "resume", "stale", "asleep", "failed"),
    "cai-pose23": ("flat_bridge",),
    "cai-start20": ("panel", "portrait", "latches"),
    "cai-key-watch": ("phase", "polls", "stalled", "wakes"),
    "cai-wall": ("tracked", "invalid", "us", "ticks", "late", "outside"),
    "cai-exec": ("ticks", "over2", "over4", "cap", "hz"),
    "cai-bw": ("state", "meter", "measured", "applied", "samples", "hold", "fail"),
    "cai-cpu": ("stage", "game", "ui", "latch", "win", "ddr", "paths", "level", "ok", "fail", "c0", "c1", "c2", "c3", "l3", "busy", "below"),
    "cai-scan": ("visible", "same", "quiet", "touch", "tq", "intervals", "gaps", "skew", "reset"),
    "cai-queue": ("activated", "next", "lost", "canceled", "retire_fail", "gate", "fallback", "stale"),
    "cai-flow": ("count", "queued", "arrive_us", "validate_us", "depth", "mask", "gaps"),
    "cai-panel": ("under", "mask", "retry", "rescued", "stuck", "reject", "ubwc_err", "live_write", "pending_write"),
    "cai-dvfs": ("stock", "stage", "row", "req_mhz", "observed_mhz", "samples", "temp_dc", "busy", "ack", "fail"),
    "cai-quiet27": ("samples", "misses"),
    "cai-poster27": ("shared", "op"),
    "cai-poster-cpu27": ("reads", "ticks"),
    "nm-opd-blur27": ("route", "n", "why", "uv", "fallback", "logical", "wide"),
    "nm-opd-load28": ("lane", "n", "load", "clear", "dc", "filled", "reuse", "reverse"),
    "nm-opd-pair28": ("fmt", "cc", "route", "pitch"),
    "cai-iris-transport28": ("step", "rc"),
    "cai-poll28": ("low", "early"),
    "cai-turn29": ("edges", "work", "raised"),
    "cai-awdl-scan": ("reuse", "channels"),
    "cai-awdl-dp": ("mode", "active", "peers", "tx", "complete"),
    "cai-awdl36": ("ba_confirmed", "rescue_queue", "rescue_complete"),
    "cai-poster29": ("client", "group", "tmp", "bitmap", "pose", "op", "state", "err", "count"),
    "cai-poster-sched29": ("reads", "reason", "count", "peak", "mc", "sleep", "hz", "game", "dt", "dmc"),
    "nm-opd-cache31": ("msl", "route"),
    "nm-opd-msl30": ("kind", "disk", "us", "n"),
    "nm-opd-half30": ("w", "h", "pitch", "bpp", "views"),
    "nm-opd-gallerybind30": ("stage", "slot", "raw", "path", "flags", "n"),
    "nm-opd-pool30": ("origin", "layout", "action", "n"),
    "nm-opd-shadow29": ("gen", "step", "pitch", "rot", "slot", "path"),
    "nm-opd-gallery29": ("slot", "n", "w", "h", "pw", "ph", "pitch", "raw", "mode", "fmt", "usage"),
    "cai-stall28": ("hangs", "level", "awake"),
    "cai-poster28": ("client", "kind", "op", "err", "count"),
    "nm-opd-reuse27": ("kind", "w", "h", "n"),
    "nm-opd-pad27": ("mode",),
    "nm-opd-store": ("applied", "guarded"),
    "nm-opd-seed": ("stale", "cs"),
    "nm-opd-wall": ("count", "waited_us", "timeouts"),
    "nm-opd-depth": ("count", "pending", "peak"),
    "nm-opd-shape": ("w", "count", "queue", "submit", "finish", "late", "slow", "turns", "invalid"),
    "cai-sleep17": ("from", "fade", "native", "epoch"),
    "vt-tiles017": ("codec", "fmt", "prepare", "retired", "rc"),
    "nm-opd-damage37": ("states", "panel", "root", "zero", "single", "passes", "empty", "fullBox"),
    "cai-ddr37": ("win", "peak_mean_pct", "eligible", "defer", "rebound"),
    "nm-opd-bands": ("turns", "split", "groups", "saved", "rd", "full"),
    "nm-opd-render36": ("demotedClear", "tries", "hits", "bytes", "rejected", "noColor"),
    "cai-ax41": ("hold", "refresh"),
    "nm-opd-pair40": ("stage", "w", "h", "n"),
    "nm-opd-card39": ("kind", "w", "h", "pose", "applied", "n"),
    "nm-opd-card-src39": ("home", "attrs", "fmt", "io", "n"),
    "cai-cache39": ("group", "rule", "tmp", "bitmap", "op", "state", "count"),
    "cai-stall39": ("windows", "polls", "phase", "timer", "ipi", "idle"),
    "nm-opd-block41": ("fmt", "size", "mips", "layout", "pitch"),
    "nm-opd-photo41": ("invalid", "slot"),
    "nm-opd-blur41": ("alias", "view", "synced", "src", "dst", "n"),
    "nm-opd-photo38": ("seq", "phase", "mask", "retired", "completed"),
    "nm-opd-pass38": ("kind", "sw", "sh", "dw", "dh", "uv", "mode", "n"),
    "cai-pose38": ("flat_wake_armed", "sent"),
    "nm-opd-poster38": ("tag", "unknown", "pitch", "fmt", "usage", "pose", "applied"),
    "nm-opd-poster37": ("surface", "label", "pose", "w", "turn"),
    "nm-opd-poster36": ("ok", "pose", "w", "turn"),
    "vt-poster036": ("fmt", "planes", "mono", "n"),
    "nm-opd-portrait": ("cs", "w", "h", "reads"),
    "nm-opd-first-view": ("clears",),
    "nm-opd-tiles": ("passes", "trimmed", "empty", "pixels"),
    "cai-ui": ("jobs", "late", "near", "slow", "floor", "boost", "hint"),
    "opd-mic-source": ("selected", "started", "channels"),
    "nm-opd-view": ("alias", "crop", "reject", "flushfail"),
    "nm-opd-sync": ("reason", "retire"),
    "cai-iris-root": ("prep", "audit", "pub", "status", "initial", "after", "owner", "live"),
    "cai-motion-reg": ("first", "settled"),
    "opd-mic-read": ("object", "selector", "capacity", "returned", "total"),
    "opd-mic-size": ("object", "selector", "capacity", "qualifier"),
    "nm-opd-region": ("saved", "reverse", "skip"),
    "nm-opd-heap": ("tiled", "compressed"),
    "opd-audio-profile": ("j720",),
    "cai-audio-flow": ("asked", "pending", "rejects", "resync", "signal", "writes", "mix"),
    "cai-clock": ("boot-rc", "flags", "sets", "store-rc"),
    "cai-mic": ("hw", "graph", "ready", "state", "starts", "periods", "status", "misses", "volume"),
    "cai-motion": ("catalogue", "accel", "orientation", "gyro", "mag", "code"),
    "iris33-video": ("phase", "stage", "err", "cb", "asid", "oas", "irqs", "core", "fw_rc", "vtpv_rc"),
    "cai-awdl-flow": ("up", "link", "node", "tx", "rx"),
    "iris33-vtpv": ("stage", "opens", "msgs", "sent", "drop", "sessions", "in", "out", "err", "err_stage", "unknown", "last_unknown"),
    "cai-sns": ("stage", "events"),
    "NativeUfs: writable": ("disk0", "ticks"),
}
cb = re.compile(r"nm-slow-cb: proc=(MercuryPosterExtension|backboardd) #\d+ ms=(\d+\.\d+) .*?rp=(\d{1,5}x\d{1,5})\b")
# Kernel relay lines can contain several records. Skip ordinary app messages
# before scanning the field map, retaining merged Iris and storage records.
field_markers = tuple((k,k + (" " if k.startswith("NativeUfs:") else ": "),v) for k,v in fields.items())
record_prefix = re.compile("|".join(re.escape(k) for k in sorted({k.split("-")[0] for k in fields})))
number = re.compile(r"\b([A-Za-z0-9_-]+)=(-?[0-9a-f]{1,16}(?:/\d{1,12}){0,7})(?=\s|$)")
join = re.compile(r"wifi-net: join finished: module result (-?\d+)\b")
radio = re.compile(r"\bdpu:\d+/\d+ .*?\bw:(\d+/\d+/\d+/-?\d+)\s+bt:")


def boot_lines(lines, ident):
    """Match complete identifiers. Two boots may have identical timestamps."""
    found = False
    for line in lines:
        if 'bootUUID' not in line:
            continue
        try:
            row = json.loads(line)
        except json.JSONDecodeError:
            continue
        if not isinstance(row, dict) or str(row.get("bootUUID", "")).lower() != str(ident):
            continue
        msg = row.get("eventMessage")
        if not isinstance(msg, str) or not row.get("timestamp"):
            continue
        pid = row.get("processID", 0)
        proc = Path(row.get("processImagePath") or "").name if pid else "kernel"
        found = True
        yield f"{proc}[{pid}] " + msg.strip().replace("\n", " ")
    if not found:
        raise ValueError("no log events matched the requested boot")


class WindowEvidence:
    """Keep requests, selected layouts and gesture decisions separate.

    A preference read, keyboard callback or an on-stage application alone
    cannot prove that a pair of distinct apps is displayed.
    """
    sender = re.compile(r"^(?:[^\[\]\n]{1,80}\s)?SpringBoard(?:\(UIKitCore\))?\[\d+\]\s+")
    request = re.compile(r"Executing request: <SBMainWorkspaceTransitionRequest:[^>\n]*?"
                         r"eventLabel: WindowManagementStyleChangedTo(Chamois|Medusa|SingleApp); "
                         r"display: Main; source: WindowingSettingsChange(?:[;>])")
    # Only count two explicit slots of ONE main-display layout. A switcher
    # snapshot might not be frontmost, so report this as a layout mention.
    pair = re.compile(r"<SBAppLayout: [^;<>]*; primary: ([\w.-]+):[^;<>]*; "
                      r"secondary: ([\w.-]+):[^;<>]*; environment: main>")
    signals = {
        "resize_enabled": "Enabling System Gesture Type: Scene Resize -",
        "resize_disabled": "Disabling System Gesture Type: Scene Resize -",
        "resize_no_side_app": "Preventing the switcher resize gesture because there isn't a side app.",
        "resize_missed": "Preventing the switcher live resize touch gesture because didn't hit test.",
        "slide_over_excluded_by_stage": "Preventing the right floating app present gesture because: chamois is enabled.",
        "slide_over_no_layout": "Preventing the right floating app present gesture because: NoFloatingAppLayouts.",
        "during_transition": "Failing multitasking gestures for reason: Window management style is changing",
    }

    def __init__(self):
        self.counts = Counter()
        self.requests = deque(maxlen=16)
        self.modes = deque(maxlen=16)
        self.payload = None

    # USB relays split the dictionary over multiple lines. boot_lines
    # flattens the same event. Never join across a sender or an event.
    def mode_payload(self, fragment):
        if len(fragment) > 1024 or len(self.payload) + len(fragment) > 1024:
            self.payload = None
            return
        self.payload += " " + fragment.strip()
        if "}" not in fragment:
            return
        payload, self.payload = self.payload.strip(), None
        if not payload.endswith("}"):
            return
        fields = {}
        for text in payload[:-1].strip().rstrip(";").split(";"):
            m = re.fullmatch(r"([A-Za-z]+)\s*=\s*([A-Za-z0-9.]+)", text.strip())
            if not m or m[1] in fields:
                return
            fields[m[1]] = m[2]
        mode = fields.get("windowingMode")
        if fields.get("displayName") == "LCD" and mode in ("Medusa", "Chamois", "SingleApp"):
            self.modes.append(mode)
            self.counts["lcd_window_mode_events"] += 1

    def observe(self, line):
        if self.payload is not None:
            if line.startswith((" ", "\t", "}")):
                self.mode_payload(line)
                return
            self.payload = None
        if "SpringBoard" not in line or not self.sender.search(line):
            return
        marker = "eventName: WindowMode; payload: {"
        if marker in line and "SBDisplayPowerLogReporter reportPowerLogEntry:" in line:
            self.payload = ""
            self.mode_payload(line.partition(marker)[2])
            return
        if "WindowManagementStyleChangedTo" in line:
            match = self.request.search(line)
            if match:
                self.requests.append(match[1])
                self.counts["settings_requests"] += 1
        if ("_unpinSplitViewApplicationGestureRecognizer receiving touch" in line and
                "isChamoisWindowingUIEnabled: YES; isSelectedAppLayoutOnStage: YES;" in line):
            self.counts["selected_on_stage"] += 1
            if "isPointerTouch: YES;" in line:
                self.counts["on_stage_pointer"] += 1
            elif "isPointerTouch: NO;" in line:
                self.counts["on_stage_non_pointer"] += 1
        if "SBAppLayout:" in line:
            for a, b in self.pair.findall(line):
                if a != b:
                    self.counts["two_app_layout_mentions"] += 1
        for name, phrase in self.signals.items():
            if phrase in line:
                self.counts[name] += 1

    def report(self):
        result = {"main_settings_requests_tail": list(self.requests),
                  "observations": dict(sorted(self.counts.items()))}
        if self.modes:
            result["lcd_window_mode_tail"] = list(self.modes)
        return result


def summarize(lines, *, windows_only=False):
    counts, results = Counter(), Counter()
    last, samples = {}, defaultdict(list)
    windows = WindowEvidence()
    for line in lines:
        windows.observe(line)
        if windows_only:
            continue
        # The USB relay includes the UIKitCore sender; NDJSON omits it.
        if "SpringBoard(UIKitCore)[" in line and "UIKeyboardVisualModeManager" in line:
            line = line.replace("SpringBoard(UIKitCore)[", "SpringBoard[", 1)
        for name, needle in events.items():
            if needle in line and all(s in line for s in qualifiers.get(name, ())):
                counts[name] += 1
        m = cb.search(line)
        if m and math.isfinite(float(m[2])):
            samples[m[1] + "/" + m[3]].append(float(m[2]))
        m = join.search(line)
        if m:
            results[m[1]] += 1
        m = radio.search(line)
        if m:
            last["wifi"] = {"power_runtime_driver_error": m[1]}
        if not record_prefix.search(line):
            continue
        for tag, marker, keys in field_markers:
            if marker in line:
                # The relay can merge both Iris rows. Each reports its own
                # stage and err, followed by nested counters and free text.
                body = line.partition(marker)[2]
                if tag == "iris33-video":
                    body = body.partition("iris33-vtpv:")[0]
                elif tag == "iris33-vtpv":
                    body = body.partition("media=(")[0].partition('log="')[0]
                picked = {k:v for k,v in number.findall(body) if k in keys}
                if tag in ("nm-opd-block41", "nm-opd-blur41"):
                    picked.update((k,v) for k,v in re.findall(
                        r"\b(src|dst|size)=([0-9]{1,5}x[0-9]{1,5})(?=\s|$)",body) if k in keys)
                if tag in ("nm-opd-poster36", "nm-opd-poster37", "nm-opd-poster38") and picked.get("pose") in ("0", "1", "2", "3", "4"):
                    tag += "-" + picked["pose"]
                elif tag == "nm-opd-pair40" and picked.get("stage") in ("1","2","3","4"):
                    tag += "-" + picked["stage"]
                elif tag == "nm-opd-card39" and picked.get("kind") in ("0","1","2","3","4"):
                    tag += "-" + picked["kind"]
                elif tag == "nm-opd-card-src39" and picked.get("home") in ("0", "1"):
                    tag += "-" + picked["home"]
                elif tag == "cai-cache39":
                    tag += "-" + "-".join(picked.get(k, "?") for k in ("group","rule","tmp","bitmap","op","state"))
                elif tag == "cai-stall39":
                    for key in ("timer","ipi","idle"):
                        if key in picked:
                            tag += "-" + key
                            break
                elif tag == "nm-opd-photo38" and picked.get("phase") in ("1", "2"):
                    tag += "-" + picked["phase"]
                elif tag == "nm-opd-pass38" and picked.get("kind") in ("0","1","2"):
                    tag += "-" + picked["kind"]
                elif tag in ("nm-opd-render36", "nm-opd-damage37"):
                    # The same plugin keeps independent totals in each client.
                    proc = re.search(r"\b(backboardd|SpringBoard)(?:\([^)]*\))?\[\d+\]", line)
                    if not proc:
                        continue
                    tag += "-" + proc[1]
                if tag == "nm-opd-load28" and picked.get("lane") in ("0", "1", "2"):
                    tag += "-" + picked["lane"]
                elif tag in ("nm-opd-pair28", "nm-opd-pool30"):
                    size = re.search(r"\bsize=(\d{1,5}x\d{1,5})(?=\s|$)", body)
                    if size:
                        picked["size"] = size[1]
                    if tag == "nm-opd-pool30":
                        axes = ("origin", "layout", "action")
                        if all(re.fullmatch(r"[0-9]{1,2}", picked.get(k, "")) for k in axes):
                            tag += "-" + "-".join(picked[k] for k in axes)
                elif tag == "nm-opd-cache31" and picked.get("msl") in ("0","1"):
                    tag += "-" + picked["msl"]
                elif tag == "nm-opd-msl30" and picked.get("kind") in ("0","1","2","3","4"):
                    tag += "-" + picked["kind"]
                elif tag == "nm-opd-gallerybind30":
                    for key,w,h in re.findall(r"\b(hw|dst)=(\d{1,5})x(\d{1,5})(?=\s|$)",body):
                        picked[key] = w + "x" + h
                    if picked.get("stage") in ("0","1","2","3") and picked.get("path") in ("0","1","2","3"):
                        tag += "-" + picked["stage"] + "-" + picked["path"]
                elif tag == "cai-poster28" and picked.get("client") in ("1","2","3","4") and picked.get("kind") in ("1","2","3","4","5"):
                    tag += "-" + picked["client"] + "-" + picked["kind"]
                elif tag in ("nm-opd-shadow29", "nm-opd-gallery29", "cai-poster29", "cai-poster-sched29", "cai-awdl-scan"):
                    # Do not let a later fallback or a different client
                    # overwrite successful route evidence. Numeric classes
                    # only. Never persist user paths, identifiers or peers.
                    if tag == "nm-opd-shadow29":
                        for key,w,h in re.findall(r"\b(logical|dst)=(\d{1,5})x(\d{1,5})(?=\s|$)", body):
                            picked[key] = w + "x" + h
                        axes = ("step", "path")
                    elif tag == "nm-opd-gallery29":
                        axes = ("slot",)
                    elif tag == "cai-poster29":
                        axes = ("client", "group", "op", "state", "tmp", "bitmap")
                    else:
                        axes = ("reason",) if tag == "cai-poster-sched29" else ("reuse",)
                    if all(re.fullmatch(r"[0-9]{1,2}", picked.get(k, "")) for k in axes):
                        tag += "-" + "-".join(picked[k] for k in axes)
                if tag in ("nm-opd-blur27", "nm-opd-pad27", "nm-opd-reuse27"):
                    for key,w,h in re.findall(r"\b(src|dst|active|plane)=(\d{1,5})x(\d{1,5})(?=\s|$)",body):
                        picked[key] = w + "x" + h
                    # Avoid losing a short switcher path to later regular frames.
                    if tag == "nm-opd-blur27" and picked.get("route") in ("0","1","2"):
                        tag += "-" + picked["route"]
                    elif tag == "nm-opd-reuse27" and picked.get("kind") in ("1","2","3"):
                        tag += "-" + picked["kind"]
                if tag == "vt-tiles017":
                    step = body.partition(" ")[0]
                    if step not in ("ests", "epti", "ecti", "crop", "invalid"):
                        continue
                    tag += "-" + step
                    for key, w, h in re.findall(r"\b(size|aperture)=(\d{1,5})x(\d{1,5})(?=\s|$)",body):
                        picked[key] = w + "x" + h
                if picked:
                    if tag == "nm-opd-shape" and picked.get("w") in ("2120", "3000"):
                        last[tag+"-"+picked["w"]] = picked
                    else:
                        last.setdefault(tag, {}).update(picked)
    if windows_only:
        return windows.report()
    return {
        "windowing": windows.report(),
        "observed_line_counts": dict(sorted(counts.items())),
        "join_module_results": dict(results),
        "last_driver_fields": last,
        "sampled_slow_commands_only": {
            label: {"count":len(vals), "median_ms":round(median(vals), 2)}
            for label, vals in sorted(samples.items())
        },
    }


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--boot-id",type=UUID,help="select one bootUUID from NDJSON")
    ap.add_argument("--windows-only",action="store_true",
                    help="only report main-display requests, layout observations and gesture decisions")
    ap.add_argument("logs", type=Path, nargs="+")
    opts = ap.parse_args()
    for index, path in enumerate(opts.logs, 1):
        src = sys.stdin if str(path) == '-' else path.open(errors="replace")
        try:
            result = summarize(boot_lines(src, opts.boot_id) if opts.boot_id else src,
                               windows_only=opts.windows_only)
            print(json.dumps({"input_index":index, **result}))
        except ValueError as error:
            ap.error(str(error))
        finally:
            if src is not sys.stdin:
                src.close()
