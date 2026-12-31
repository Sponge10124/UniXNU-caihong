#!/usr/bin/env python3
"""Build all R5 24A446 userland runtime assets cleanly from user-supplied IPSW DMGs & open-source repos.

Zero dependency on any pre-existing boot.img! Builds:
  1. wallpaper/   — 6 CAML/PNG wallpaper overlays (iPadOS_17 Background/Floating + Lake x 2 sizes,
                    all 20 unique HEICs converted via macOS sips directly from 043-68950-668.dmg)
  2. safari/      — MobileSafariSettings.bundle (983 files ZBM-decoded from 043-69297-793.dmg,
                    cryptographically verified against 043-69297-793.dmg.trustcache)
  3. launch-logs/ — r5-logs-24A446-b61589fc/{launchd.plist,launchd.plist.sig} redirecting
                    com.apple.servicesintelligenced logs out of /tmp
  4. bluetooth/   — QcaBluetooth iOS 27 userland (BlueTool, bluetoothd, QcaBTType0.dylib, QcaBluetooth.runtime)
  5. wifi/        — unixnu-wpa_supplicant + org.unixnu.wifi.supplicant.plist + wpa_supplicant.conf
"""
import argparse
import ctypes as ct
import hashlib
import json
import os
import plistlib
import re
import runpy
import shutil
import struct
import subprocess as sp
import sys
import tempfile
from pathlib import Path

WORKSPACE = Path(__file__).resolve().parents[3]
BOOT_RUNTIME = WORKSPACE / "upstream/UniXNU/scripts/build-boot-runtime.py"
QBT_BUILDER = WORKSPACE / "upstream/QcaBluetooth/tools/build-userland.py"
WPA_BUILDER = WORKSPACE / "drivers/ath12k-wifi-awdl/Ath12kWifi/tools/build-supplicant.py"

SIZES = ("1032w-1376h", "834w-1210h")
WALLPAPER_LAYERS = {
    "wallpaper": ("7570.iPadOS_17", "Background", 2),
    "wallpaper-floating": ("7570.iPadOS_17", "Floating", 13),
    "wallpaper-lake": ("7560.Lake", "Background", 5),
}
WALLPAPER_TREE_SHA = "d0ee450477ed4722a86de621c4c645249dca0dad0f7887c397e4bea66495cb86"

SAFARI_DMG_SHA = "37f1a44e69120d0a1bab947bb4d69714e2e0dcfb9a8d75c13b71df336463a408"
SAFARI_TC_SHA = "821af680e62806b57e777f65a97c88a696eb0ce6f87d9aebf91570380de527d7"
SAFARI_TREE_SHA = "1e7bb075b7f085d032713a5eb0d7c973aae315107a2994df8e68596d30c7b245"
SAFARI_SOURCE = "System/Library/PreferenceBundles/MobileSafariSettings.bundle/"
SAFARI_TARGET = "preboot/Cryptexes/App/" + SAFARI_SOURCE

LAUNCH_LABEL = "com.apple.servicesintelligenced"
LAUNCH_JOB = "/System/Library/LaunchDaemons/" + LAUNCH_LABEL + ".plist"
LAUNCH_EXEC = "/System/Library/PrivateFrameworks/ServicesIntelligence.framework/servicesintelligenced"
LAUNCH_OLD = "/tmp/servicesintelligenced.log"
LAUNCH_NEW = "/private/var/mobile/Library/Logs/servicesintelligenced.log"
LAUNCH_FOLDER = "r5-logs-24A446-b61589fc"
LAUNCH_SYSTEM_SHA = "7291b582e38f721c69474e266ee669a7f83cf62fe085b08c76dcc6f5e66a6016"
LAUNCH_OUT_SHA = "b61589fc62832a15505f47718e3ca23f1ae5bdc8074ae465e0331af49e3c5da8"
LAUNCH_SIG_SHA = "348488ef2ecefde8458f1ceae4275c8993999402c0cf1562ce42a938e22d2419"
LAUNCH_CDHASH = "9f91f899d8bef254adb62b0b943972472d3ee656"

SUPPLICANT_PLIST = """<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
\t<key>KeepAlive</key>
\t<true/>
\t<key>Label</key>
\t<string>org.unixnu.wifi.supplicant</string>
\t<key>ProcessType</key>
\t<string>Interactive</string>
\t<key>ProgramArguments</key>
\t<array>
\t\t<string>/usr/libexec/unixnu-wpa_supplicant</string>
\t\t<string>-Dsheng</string>
\t\t<string>-ien0</string>
\t\t<string>-c/private/var/ngpu/etc/wifi/wpa_supplicant.conf</string>
\t\t<string>-q</string>
\t\t<string>-s</string>
\t</array>
\t<key>RunAtLoad</key>
\t<true/>
\t<key>ThrottleInterval</key>
\t<integer>3</integer>
\t<key>Umask</key>
\t<integer>63</integer>
\t<key>UserName</key>
\t<string>root</string>
</dict>
</plist>
"""

SUPPLICANT_CONF = "# Networks arrive from the native Wi-Fi control channel.\nap_scan=1\n"


def sha256_file(path: Path) -> str:
    with path.open("rb") as fp:
        return hashlib.file_digest(fp, "sha256").hexdigest()


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def cdhash_of(path: Path, detached: Path | None = None) -> str:
    opts = ["--detached", str(detached)] if detached else []
    sp.run(["codesign", "--verify", "--strict", *opts, str(path)], check=True)
    out = sp.check_output(["codesign", "-dvvvv", *opts, str(path)], stderr=sp.STDOUT, text=True)
    m = re.search(r"^CDHash=([0-9a-f]{40})$", out, re.M)
    assert m, out
    return m.group(1)


def _wp_layer(name: str, small: int) -> str:
    title, part, _ = WALLPAPER_LAYERS[name]
    size = SIZES[small] + "@2x~ipad"
    base = "Library/Wallpaper/Collections/" + title.split(".")[1] + "~ipad.wallpaperCollection/Wallpapers"
    return f"{base}/{title}-{size}.wallpaper/{title}_{part}-{size}.ca"


def build_wallpapers(os_dmg: Path, out: Path) -> dict:
    dest = out / "wallpaper"
    summary_p = dest / "summary.json"
    if summary_p.is_file():
        print(f"  [SKIP] wallpaper overlays already built ({dest})", flush=True)
        return json.loads(summary_p.read_text())

    shutil.rmtree(dest, ignore_errors=True)
    dest.mkdir(parents=True)
    with tempfile.TemporaryDirectory(prefix="wp-24a446-") as work:
        wp = Path(work)
        src_root = wp / "extracted"
        sp.run([
            "7zz", "x", "-tAPFS", "-y", f"-o{src_root}", str(os_dmg),
            "Library/Wallpaper/Collections/Lake~ipad.wallpaperCollection/Wallpapers/*",
            "Library/Wallpaper/Collections/iPadOS_17~ipad.wallpaperCollection/Wallpapers/*",
        ], check=True, stdout=sp.DEVNULL)

        # Verify immutable 24A446 wallpaper source tree hash
        h = hashlib.sha256()
        files = sorted(p for p in src_root.rglob("*") if p.is_file())
        assert len(files) == 64 and not any(p.is_symlink() for p in files), len(files)
        for p in files:
            h.update(p.relative_to(src_root).as_posix().encode() + b"\0" + bytes.fromhex(sha256_file(p)))
        assert h.hexdigest() == WALLPAPER_TREE_SHA, f"24A446 wallpaper source mismatch: {h.hexdigest()}"

        # Convert all 20 unique HEICs once via macOS sips -> PNG
        # Match UniXNU make-wallpaper-overlay.py: scale wallpaper-floating shapes wider than 1000 px
        # to width // 3 (blurred alpha shapes stretch to layer bounds; full-res exceeds 64 MiB NGPUADD2).
        png_cache: dict[tuple[str, str], bytes] = {}
        conv_dir = wp / "png"
        conv_dir.mkdir()
        for name, (_, _, expected_cnt) in WALLPAPER_LAYERS.items():
            assets = sorted((src_root / _wp_layer(name, 0) / "assets").glob("*.HEIC"))
            assert len(assets) == expected_cnt, (name, len(assets))
            for heic in assets:
                png_name = heic.stem.replace(" ", "-") + ".png"
                out_png = conv_dir / f"{name}__{png_name}"
                resize = []
                if name == "wallpaper-floating":
                    width = int(sp.check_output(["/usr/bin/sips", "-g", "pixelWidth", str(heic)], text=True).split()[-1])
                    if width > 1000:
                        resize = ["-Z", str(width // 3)]
                sp.run(["/usr/bin/sips", *resize, "-s", "format", "png", str(heic), "--out", str(out_png)],
                       check=True, stdout=sp.DEVNULL)
                data = out_png.read_bytes()
                assert data.startswith(b"\x89PNG\r\n\x1a\n"), out_png
                png_cache[(name, heic.stem)] = data

        # Emit all 6 profile directories (3 collections x 2 sizes)
        total_files = 0
        for small in (0, 1):
            for name, (_, _, expected_cnt) in WALLPAPER_LAYERS.items():
                tag = name + ("-834" if small else "")
                layer_src = src_root / _wp_layer(name, small)
                caml = (layer_src / "main.caml").read_text()
                folder = dest / tag
                folder.mkdir(parents=True)
                for aux in ("index.xml", "assetManifest.caml"):
                    shutil.copy2(layer_src / aux, folder / aux)
                    total_files += 1
                for heic in sorted((layer_src / "assets").glob("*.HEIC")):
                    png_name = heic.stem.replace(" ", "-") + ".png"
                    (folder / png_name).write_bytes(png_cache[(name, heic.stem)])
                    total_files += 1
                    before = "assets/" + heic.name.replace(" ", "%20")
                    assert before in caml, (tag, before)
                    for prefix in ("", "/"):
                        caml = caml.replace(f'"{prefix}{before}"', f'"{prefix}{png_name}"')
                assert ".HEIC" not in caml and ".heic" not in caml.lower(), tag
                (folder / "main.caml").write_text(caml)
                total_files += 1

    info = {"profiles": 6, "unique_heics_converted": len(png_cache), "total_files": total_files}
    summary_p.write_text(json.dumps(info, indent=2) + "\n")
    print(f"PASS wallpaper overlays: 6 profiles, {len(png_cache)} HEICs -> PNG, {total_files} files", flush=True)
    return info


def _zbm_decode(data: bytes, decode_fn) -> bytes:
    (table,) = struct.unpack_from("<I", data)
    assert 8 <= table <= len(data) and table % 4 == 0
    offsets = struct.unpack_from(f"<{table // 4}I", data)
    assert offsets[-1] == len(data)
    dst = ct.create_string_buffer(65537)
    out = bytearray()
    for a, b in zip(offsets, offsets[1:]):
        assert a < b <= len(data)
        size = decode_fn(dst, len(dst), data[a:b], b - a, None, 0x702)
        assert 0 < size <= 65536
        out.extend(dst.raw[:size])
    return bytes(out)


def build_safari(app_dmg: Path, app_tc: Path, out: Path) -> dict:
    dest = out / "safari"
    summary_p = dest / "summary.json"
    if summary_p.is_file():
        print(f"  [SKIP] Safari settings bundle already staged ({dest})", flush=True)
        return json.loads(summary_p.read_text())

    assert sha256_file(app_dmg) == SAFARI_DMG_SHA, f"App Cryptex DMG SHA mismatch: {app_dmg}"
    assert sha256_file(app_tc) == SAFARI_TC_SHA, f"App Cryptex TrustCache SHA mismatch: {app_tc}"

    listing = sp.check_output(["7zz", "l", "-tAPFS", "-sns", "-slt", str(app_dmg), SAFARI_SOURCE + "*"], text=True)
    entries = {}
    for block in listing.split("\n\n"):
        rec = dict(line.split(" = ", 1) for line in block.splitlines() if " = " in line)
        name = rec.get("Path", "")
        if name.startswith(SAFARI_SOURCE) and rec.get("Mode", "").startswith("-"):
            entries[name] = rec
    regular = [n for n in entries if ":" not in n]
    assert len(regular) == 983, len(regular)

    decode = ct.CDLL("/usr/lib/libcompression.dylib").compression_decode_buffer
    decode.restype = ct.c_size_t
    decode.argtypes = [ct.c_void_p, ct.c_size_t, ct.c_char_p, ct.c_size_t, ct.c_void_p, ct.c_uint]

    shutil.rmtree(dest, ignore_errors=True)
    bundle_root = dest / "bundle"
    bundle_root.mkdir(parents=True)
    items = []
    for suffix in (":com.apple.ResourceFork", ""):
        names = [n for n in regular if (entries[n]["Method"] == "ZBM-rsrc") == bool(suffix)]
        buf = sp.check_output([
            "7zz", "e", "-tAPFS", "-so", *(["-sns"] if suffix else []),
            str(app_dmg), *(n + suffix for n in names),
        ])
        at = 0
        for name in names:
            length = int(entries[name + suffix]["Size"])
            data = buf[at : at + length]
            at += length
            if suffix:
                data = _zbm_decode(data, decode)
            assert len(data) == int(entries[name]["Size"]), name
            mode = {"-rwxr-xr-x": 0o755, "-rw-r--r--": 0o644}[entries[name]["Mode"]]
            rel = name[len(SAFARI_SOURCE) :]
            items.append((rel, mode, data))
            target = bundle_root / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
            target.chmod(mode)
        assert at == len(buf)

    h = hashlib.sha256()
    for rel, mode, data in sorted(items):
        h.update(rel.encode() + b"\0" + struct.pack("<I", mode) + hashlib.sha256(data).digest())
    assert h.hexdigest() == SAFARI_TREE_SHA, f"Safari bundle digest mismatch: {h.hexdigest()}"

    info = {"files": len(items), "tree_sha256": SAFARI_TREE_SHA, "target_prefix": SAFARI_TARGET.rstrip("/")}
    summary_p.write_text(json.dumps(info, indent=2) + "\n")
    print(f"PASS Safari MobileSafariSettings.bundle: {len(items)} files verified ({SAFARI_TREE_SHA[:16]})", flush=True)
    return info


def build_launch_logs(os_dmg: Path, out: Path) -> dict:
    dest = out / "launch-logs"
    summary_p = dest / "summary.json"
    if summary_p.is_file():
        print(f"  [SKIP] launch-logs already built ({dest})", flush=True)
        return json.loads(summary_p.read_text())

    shutil.rmtree(dest, ignore_errors=True)
    folder = dest / LAUNCH_FOLDER
    folder.mkdir(parents=True)

    raw_plist = sp.check_output(["7zz", "x", "-so", "-tAPFS", str(os_dmg), "System/Library/xpc/launchd.plist"])
    assert sha256_bytes(raw_plist) == LAUNCH_SYSTEM_SHA, "Unexpected 24A446 System/Library/xpc/launchd.plist"
    table = plistlib.loads(raw_plist)
    jobs = table["LaunchDaemons"]
    assert len(jobs) == 715 and LAUNCH_JOB in jobs
    job = jobs[LAUNCH_JOB]
    assert job["UserName"] == "mobile" and job["ProgramArguments"] == [LAUNCH_EXEC]
    assert job["StandardOutPath"] == LAUNCH_OLD and job["StandardErrorPath"] == LAUNCH_OLD
    jobs[LAUNCH_JOB] = job | {"StandardOutPath": LAUNCH_NEW, "StandardErrorPath": LAUNCH_NEW}

    plist_path = folder / "launchd.plist"
    plist_path.write_bytes(plistlib.dumps(table, fmt=plistlib.FMT_XML, sort_keys=False))
    sp.run(["plutil", "-convert", "binary1", str(plist_path)], check=True)
    assert plistlib.loads(plist_path.read_bytes()) == table

    runtime_mod = runpy.run_path(str(BOOT_RUNTIME))
    signed = runtime_mod["sign_launchd_cache"](plist_path)
    sig_path = folder / "launchd.plist.sig"
    assert sha256_file(plist_path) == LAUNCH_OUT_SHA
    assert sha256_file(sig_path) == LAUNCH_SIG_SHA
    assert signed["cdhash"] == LAUNCH_CDHASH

    info = {
        "folder": LAUNCH_FOLDER,
        "plist_sha256": LAUNCH_OUT_SHA,
        "sig_sha256": LAUNCH_SIG_SHA,
        "cdhash": LAUNCH_CDHASH,
    }
    summary_p.write_text(json.dumps(info, indent=2) + "\n")
    print(f"PASS launch-logs: {LAUNCH_FOLDER}/launchd.plist CDHash={LAUNCH_CDHASH}", flush=True)
    return info


def build_bluetooth(os_dmg: Path, out: Path) -> dict:
    dest = out / "bluetooth"
    summary_p = dest / "report.json"
    if summary_p.is_file() and (dest / "bin/bluetoothd").is_file():
        print(f"  [SKIP] QcaBluetooth userland already built ({dest})", flush=True)
        return json.loads(summary_p.read_text())

    shutil.rmtree(dest, ignore_errors=True)
    dest.mkdir(parents=True)
    with tempfile.TemporaryDirectory(prefix="bt-24a446-") as tmp:
        btd = Path(tmp) / "bluetoothd"
        btd.write_bytes(sp.check_output(["7zz", "x", "-so", "-tAPFS", str(os_dmg), "usr/sbin/bluetoothd"]))
        sp.run([
            sys.executable, "-B", str(QBT_BUILDER),
            str(dest), "--bluetoothd", str(btd), "--os", "ios27", "--pagesize", "4096",
        ], check=True)
    rep = json.loads(summary_p.read_text())
    runtime_meta = {
        "files": {k: v["sha256"] for k, v in rep["files"].items()},
        "native_input_sha256": rep["native_input_sha256"],
    }
    (dest / "bin/QcaBluetooth.runtime").write_text(json.dumps(runtime_meta, sort_keys=True))
    print(f"PASS QcaBluetooth iOS 27 userland -> {dest}", flush=True)
    return rep


def build_wifi_supplicant(out: Path) -> dict:
    dest = out / "wifi"
    summary_p = dest / "summary.json"
    if summary_p.is_file() and (dest / "wifi-bin/unixnu-wpa_supplicant").is_file():
        print(f"  [SKIP] unixnu-wpa_supplicant already built ({dest})", flush=True)
        return json.loads(summary_p.read_text())

    sp.run([sys.executable, "-B", str(WPA_BUILDER), "--target", "ios"], check=True)
    built_bin = WORKSPACE / "drivers/ath12k-wifi-awdl/Ath12kWifi/out/wpa-ios/bin/wpa_supplicant"
    assert built_bin.is_file(), f"Missing built wpa_supplicant: {built_bin}"

    shutil.rmtree(dest, ignore_errors=True)
    for sub in ("wifi-bin", "daemons", "etc/wifi"):
        (dest / sub).mkdir(parents=True)

    dst_bin = dest / "wifi-bin/unixnu-wpa_supplicant"
    shutil.copy2(built_bin, dst_bin)
    dst_bin.chmod(0o755)
    sp.run([
        "codesign", "--force", "--sign", "-", "--pagesize", "4096",
        "--identifier", "org.unixnu.wifi.supplicant", str(dst_bin),
    ], check=True)
    cdh = cdhash_of(dst_bin)

    (dest / "daemons/org.unixnu.wifi.supplicant.plist").write_text(SUPPLICANT_PLIST)
    (dest / "etc/wifi/wpa_supplicant.conf").write_text(SUPPLICANT_CONF)

    info = {"binary_sha256": sha256_file(dst_bin), "cdhash": cdh}
    summary_p.write_text(json.dumps(info, indent=2) + "\n")
    print(f"PASS unixnu-wpa_supplicant CDHash={cdh}", flush=True)
    return info


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ipsw-cache", type=Path, default=WORKSPACE / "build/ipsw/24A446")
    ap.add_argument("--out", type=Path, default=WORKSPACE / "build/extras-24A446")
    ap.add_argument("--only", choices=("all", "wallpaper", "safari", "launch-logs", "bluetooth", "wifi"), default="all")
    args = ap.parse_args()

    cache = args.ipsw_cache.resolve()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    os_dmg = cache / "043-68950-668.dmg"
    app_dmg = cache / "043-69297-793.dmg"
    app_tc = cache / "043-69297-793.dmg.trustcache"

    if args.only in ("all", "wallpaper"):
        build_wallpapers(os_dmg, out)
    if args.only in ("all", "safari"):
        build_safari(app_dmg, app_tc, out)
    if args.only in ("all", "launch-logs"):
        build_launch_logs(os_dmg, out)
    if args.only in ("all", "bluetooth"):
        build_bluetooth(os_dmg, out)
    if args.only in ("all", "wifi"):
        build_wifi_supplicant(out)


if __name__ == "__main__":
    main()
