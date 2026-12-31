#!/usr/bin/env python3
"""Pack complete R5 24A446 gpuaddon.bin (NGPUADD2 <= 64 MiB), trustcache.bundle, per-user ADT,
FAT ESP payload.img, uefi-chunks ramdisk, and Android boot.img for OPD2404 (OnePlus Pad Pro / SM8650).

Host-only packaging & full readback verification; NEVER flashes to any connected device.
Supports:
  - Universal 4.75 GiB RAM profile (always built using firmware/uefi/SILICIUM_UEFI.fd -> boot-4.75g.img / boot.img)
  - 12.952 GiB primary & 12.9526 GiB trial profiles (built when firmware/uefi/SILICIUM_UEFI_R5_13G.fd is supplied!)
  - Per-user device identity via env vars (UNIXNU_UNIQUE_CHIP_ID, OPD_SERIAL_NUMBER, OPD_WIFI_MAC, OPD_BT_MAC)
  - Optional --data-reset 1|2 for first-install initialization (or use the DarwinBoot "Install and boot" menu entry)
"""
import argparse
import hashlib
import json
import os
import plistlib
import re
import shutil
import struct
import subprocess as sp
import sys
import tempfile
import time
import tomllib
import zlib
from pathlib import Path
from types import SimpleNamespace

WORKSPACE = Path(__file__).resolve().parents[3]
OS_PROFILE = "ipados-27.0.1-24A446"
TREE_DEFAULT = WORKSPACE / "build/unixnu-out/caihong" / OS_PROFILE / "opd2404_ipados/tree"
OUT_DEFAULT = WORKSPACE / "build/release-24A446"
UEFI_DIR = WORKSPACE / "board/uefi"
DTS_HW = WORKSPACE / "board/device/dts/caihong.dts"

HIGH_BASE = 0x8C0000000
HIGH_OLD_LEN = 0x140000000   # 5.00 GiB (universal FD)
HIGH_NEW_LEN = 0x340000000   # 13.00 GiB (R5 13G FD for 16 GB RAM SKU)
WINDOW_4G = 0x130000000      # 4.75 GiB
WINDOW_13G = 0x33CF00000     # 12.9521484375 GiB (device-tested R5 primary)
WINDOW_TRIAL = 0x33CF80000   # 12.95263671875 GiB (+512 KiB trial)
J522_PRODUCT_ID = bytes.fromhex("1e8cde9590626720064ec3ad3ca99379505f6e1b")
ADDON_LIMIT = 64 << 20       # 64 MiB NGPUADD2 limit

# Exact R5 verified kernel boot arguments
R5_KERNEL_ARGS = [
    "bluetooth=1", "no-lc=1", "vsync=120", "data-persist=2", "data-fua=1", "log=0",
    "fb-gpu=0", "opd-widget-budget=1", "early-retire=0", "vsync-fixed=1",
    "cai-rpmh-tcs1=1", "cai-wlan-passive=1", "cai-wlan-prep=1", "armcpu-edge=1",
    "cai-dvfs=1", "cai-bt=1", "cai-audio=1", "cai-bl=1", "cai-sns=1", "cai-board-hal=1",
    "debug=0x14e", "kt_fixed_zones=120", "-no_slto_panic", "use_contiguous_hint=0",
    "native-source-storage=1", "native-ufs-root=1",
    "offline-mobile-graphics-load=1", "offline-mobile-graphics-client=1",
    "offline-legacy-register=1", "offline-legacy-gop=1", "offline-legacy-unit-scale=2",
    "offline-legacy-pm=1", "offline-legacy-validate=1", "offline-legacy-transfer=1",
    "offline-legacy-cpu-present=1", "offline-legacy-phase=4",
    "offline-key-events=1", "aks=1", "aks-sls=3",
    "offline-hid-input=1", "offline-hid-home=1",
    "touch=4", "touch-hid=1", "touch-point=1",
    "usb=1", "adsp=2", "battery=1", "usb-sdp-ma=0", "charge-auth=0",
    "gpu-power=9", "gpu-metal=1", "fb-bgra=1", "fb-half=2", "gpu-addon=1",
    "ca-triple-buffer=1", "ca-free-wakeup=1",
    "smp=1", "armcpu-spi-ipi=1", "armcpu-self-ipi=1",
    "ml-timeout-lock-panic-scale=40", "disable-watchdogd=1", "lite=1",
    "appsync=1", "opd2404-iris33=0", "vt-paravirt=0",
]


def find_fw(*candidates: str) -> Path | None:
    for rel in candidates:
        p = WORKSPACE / rel
        if p.is_file():
            return p
    return None


def sha256_file(path: Path) -> str:
    with path.open("rb") as fp:
        return hashlib.file_digest(fp, "sha256").hexdigest()


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def resolve_chip_id() -> str:
    return os.environ.get("UNIXNU_UNIQUE_CHIP_ID", "").strip() or "00000001"


def resolve_mac(env_name: str, salt: bytes, chip_id: str) -> bytes:
    raw = os.environ.get(env_name, "").strip().replace(":", "").replace("-", "")
    if raw:
        b = bytes.fromhex(raw)
        if len(b) != 6:
            raise SystemExit(f"{env_name} must be 6 bytes (12 hex chars)")
        return b
    digest = bytearray(hashlib.sha256(salt + chip_id.encode()).digest()[:6])
    digest[0] = (digest[0] | 0x02) & 0xFE  # locally-administered unicast MAC
    return bytes(digest)


def cdhash_of(path: Path, detached: Path | None = None) -> str:
    opts = ["--detached", str(detached)] if detached else []
    sp.run(["codesign", "--verify", "--strict", *opts, str(path)], check=True)
    out = sp.check_output(["codesign", "-dvvvv", *opts, str(path)], stderr=sp.STDOUT, text=True)
    m = re.search(r"^CDHash=([0-9a-f]{40})$", out, re.M)
    assert m, f"No CDHash for {path}"
    return m.group(1)


def _pad8(data: bytes) -> bytes:
    rem = len(data) & 7
    return data if rem == 0 else data + bytes(8 - rem)


def _compress_entry(name: str, body: bytes) -> bytes:
    packed = zlib.compress(body, 9)
    # Match R5/safari.py: use 7zz optimal deflate on large non-PNG payloads to stay well under 64 MiB
    if len(body) >= 128 * 1024 and not name.endswith(".png"):
        gz = sp.check_output(
            ["7zz", "a", "-an", "-tgzip", "-si", "-so", "-bd", "-mx=9", "-mfb=258", "-mpass=7"],
            input=body,
            stderr=sp.PIPE,
        )
        assert gz[:4] == b"\x1f\x8b\x08\x00" and zlib.decompress(gz, 31) == body
        cand = b"\x78\xda" + gz[10:-8] + struct.pack(">I", zlib.adler32(body))
        assert zlib.decompress(cand) == body
        if len(cand) < len(packed):
            packed = cand
    return packed


def build_gpuaddon(
    out_addon: Path,
    metal_bundle: Path,
    hal_bundle: Path,
    appsync_dir: Path,
    extras_dir: Path,
) -> tuple[bytes, list[str]]:
    """Build NGPUADD2 archive (<= 64 MiB) and collect every signed executable/sig CDHash."""
    entries: list[tuple[str, int, bytes]] = []
    cdhashes: list[str] = []

    def add_dir(prefix: str, src_dir: Path, *, collect_macho: bool = False, skip_names=()):
        assert src_dir.is_dir(), f"Missing addon source directory: {src_dir}"
        for p in sorted(src_dir.rglob("*")):
            if not p.is_file() or p.name in skip_names:
                continue
            rel = p.relative_to(src_dir).as_posix()
            name = f"{prefix}/{rel}" if prefix else rel
            data = p.read_bytes()
            mode = 0o755 if (p.stat().st_mode & 0o111) else 0o644
            entries.append((name, mode, data))
            if collect_macho and data[:4] in (b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe"):
                # Keep nested Apple-signed extensions (e.g., SpringBoardDiagnosticExtension) untouched;
                # collect strict-verified CDHashes for all ad-hoc signed executables.
                try:
                    cdhashes.append(cdhash_of(p))
                except sp.CalledProcessError:
                    pass

    # 1. NativeAdrenoMetal.bundle + publish marker
    entries.append(("addons/NativeAdrenoMetal.publish", 0o644, b"1\n"))
    add_dir("addons/NativeAdrenoMetal.bundle", metal_bundle, collect_macho=False)
    cdhashes.append(cdhash_of(metal_bundle))

    # 2. ShengAudio.driver HAL
    add_dir("board-audio/ShengAudio.driver", hal_bundle, collect_macho=False)
    cdhashes.append(cdhash_of(hal_bundle))

    # 3. AppSync (lib, libexec, helper, coreservices)
    for sub in ("lib", "libexec", "helper", "coreservices"):
        add_dir(f"appsync/{sub}", appsync_dir / sub, collect_macho=True)

    # 4. QcaBluetooth iOS 27 userland
    bt_dir = extras_dir / "bluetooth"
    add_dir("bluetooth-bin", bt_dir / "bin", collect_macho=True)
    add_dir("bluetooth-lib", bt_dir / "lib", collect_macho=True)

    # 5. Wi-Fi wpa_supplicant + plist + conf
    wifi_dir = extras_dir / "wifi"
    add_dir("wifi-bin", wifi_dir / "wifi-bin", collect_macho=True)
    add_dir("daemons", wifi_dir / "daemons")
    add_dir("etc/wifi", wifi_dir / "etc/wifi")

    # 6. Proprietary vendor firmware staged from user's firmware/
    # Note: Adreno 750 firmware is already embedded into kernel.macho by build-adreno750-kits.py.
    # Only WCN7850 Wi-Fi firmware is loaded from /private/var/ngpu/firmware/ at runtime
    # (vpu33_4v.mbn is only needed if enabling experimental opd2404-iris33=1).
    wcn_dir = WORKSPACE / "firmware/wcn7850"
    add_dir("firmware/ath12k/WCN7850/hw2.0", wcn_dir, skip_names=("manifest.json",))

    # 7. R5 launchd log redirect cache (r5-logs-24A446-b61589fc)
    ll_dir = extras_dir / "launch-logs/r5-logs-24A446-b61589fc"
    add_dir("r5-logs-24A446-b61589fc", ll_dir)
    cdhashes.append(cdhash_of(ll_dir / "launchd.plist", ll_dir / "launchd.plist.sig"))

    # 8. 6 PNG/CAML Wallpaper overlays
    wp_dir = extras_dir / "wallpaper"
    for prof in ("wallpaper", "wallpaper-834", "wallpaper-floating", "wallpaper-floating-834", "wallpaper-lake", "wallpaper-lake-834"):
        add_dir(prof, wp_dir / prof)

    # 9. Safari MobileSafariSettings.bundle (983 files, trusted by stock Cryptex1,AppTrustCache)
    add_dir(
        "preboot/Cryptexes/App/System/Library/PreferenceBundles/MobileSafariSettings.bundle",
        extras_dir / "safari/bundle",
    )

    # Validate uniqueness & pack NGPUADD2
    seen = set()
    for n, _, _ in entries:
        assert n.casefold() not in seen, f"Duplicate addon entry: {n}"
        seen.add(n.casefold())

    out = bytearray(struct.pack("<8sIIQ", b"NGPUADD2", len(entries), 0, 0))
    for name, mode, body in entries:
        raw = name.encode() + b"\0"
        packed = _compress_entry(name, body)
        out.extend(struct.pack("<IIQQ", len(raw), mode, len(body), len(packed)))
        out.extend(_pad8(raw))
        out.extend(_pad8(packed))
    assert len(out) <= ADDON_LIMIT, f"gpuaddon.bin exceeds 64 MiB limit ({len(out):,} B)"
    struct.pack_into("<Q", out, 16, len(out))
    out_addon.write_bytes(out)
    print(f"PASS NGPUADD2 {out_addon.name}: {len(entries)} entries, {len(out):,} B ({ADDON_LIMIT - len(out):,} B free)", flush=True)
    return bytes(out), sorted(set(cdhashes))


def build_trustcache_bundle(ipsw_cache: Path, cdhashes: list[str], out_bundle: Path) -> bytes:
    """Pack 3 stock 24A446 Apple trustcaches (Static, SystemOS, App) + sorted engineering module."""
    sys.path.insert(0, str(WORKSPACE / "upstream/UniXNU/scripts"))
    from unixnu import ipsw as uipsw

    im4ps = sorted(ipsw_cache.glob("*.trustcache"))
    # Ensure exact order: StaticTrustCache (043-68950-668), SystemTrustCache (043-69086-713), AppTrustCache (043-69297-793)
    ordered_candidates = (
        ("043-68950-668.dmg.aea.trustcache", "043-68950-668.dmg.trustcache"),
        ("043-69086-713.dmg.aea.trustcache", "043-69086-713.dmg.trustcache"),
        ("043-69297-793.dmg.trustcache", "043-69297-793.dmg.aea.trustcache"),
    )
    modules = []
    for cands in ordered_candidates:
        p = next((ipsw_cache / nm for nm in cands if (ipsw_cache / nm).is_file()), None)
        assert p is not None, f"Missing 24A446 trustcache in {ipsw_cache}: tried {cands} (run `--stage ipsw` first)"
        modules.append(uipsw.im4p_payload(p.read_bytes()))

    with tempfile.TemporaryDirectory(prefix="tc-24a446-") as tmp:
        base_tc = Path(tmp) / "base.bundle"
        # Pack header: count + offsets + modules
        hdr_sz = 4 + 4 * len(modules)
        offs, off = [], hdr_sz
        for m in modules:
            offs.append(off)
            off += len(m)
        base_tc.write_bytes(struct.pack(f"<I{len(modules)}I", len(modules), *offs) + b"".join(modules))
        sp.run([
            sys.executable, "-B",
            str(WORKSPACE / "upstream/UniXNU/scripts/trust-append-module.py"),
            str(base_tc), str(out_bundle), *cdhashes,
        ], check=True)
    blob = out_bundle.read_bytes()
    print(f"PASS trustcache.bundle: 3 stock + 1 engineering module ({len(cdhashes)} CDHashes, {len(blob):,} B)", flush=True)
    return blob


def _adt_prop(name: str, val: bytes) -> bytes:
    return struct.pack("<32sI", name.encode(), len(val)) + val + bytes(-len(val) % 4)


def _inject_adt_children(
    adt_bytes: bytes,
    wifi_mac: bytes,
    bt_mac: bytes,
    dram_bank: int,
    window_bytes: int,
) -> bytes:
    """Inject /product/audio (acoustic-id=2029), /product/compass, /arm-io/wlan & /arm-io/bluetooth,
    and update /chosen/dram-size & /chosen/darwinboot-memory-size to match the selected RAM profile."""
    buf = bytearray(adt_bytes)

    def parse_tree(data: bytes):
        nodes = {}
        child_map = {}

        def walk(pos: int, parent: str) -> int:
            cnt, nkids = struct.unpack_from("<II", data, pos)
            at = pos + 8
            props = {}
            for _ in range(cnt):
                k, ln = struct.unpack_from("<32sI", data, at)
                ln &= 0x7FFFFFFF
                at += 36
                props[k.rstrip(b"\0").decode()] = data[at : at + ln]
                at += (ln + 3) & ~3
            nm = props["name"].rstrip(b"\0").decode()
            path = f"{parent}/{nm}" if pos else ""
            nodes[path] = props
            child_map[path] = []
            if pos:
                child_map[parent].append(path)
            for _ in range(nkids):
                at = walk(at, path)
            return at

        assert walk(0, "") == len(data), "ADT parse error"
        return nodes, child_map

    nodes, child_map = parse_tree(bytes(buf))
    # Patch /chosen DRAM bank and owned window size (devicetree.generate enforces caihong.dts's
    # 2 GiB base node and 2 MiB owned-memory alignment, whereas R5 uses 5 GiB / 13 GiB banks
    # and 13263 MiB / 13263.5 MiB windows matching Tuning/R5/image.py).
    assert nodes["/chosen"]["dram-base"] == struct.pack("<Q", HIGH_BASE), "Unexpected /chosen/dram-base"
    nodes["/chosen"]["dram-size"] = struct.pack("<Q", dram_bank)
    nodes["/chosen"]["darwinboot-memory-size"] = struct.pack("<Q", window_bytes)

    # Add /product/audio and /product/compass
    if "/product/audio" not in nodes:
        nodes["/product/audio"] = {"name": b"audio\0", "acoustic-id": struct.pack("<I", 2029)}
        child_map["/product/audio"] = []
        child_map["/product"].append("/product/audio")
    if "/product/compass" not in nodes:
        nodes["/product/compass"] = {"name": b"compass\0"}
        child_map["/product/compass"] = []
        child_map["/product"].append("/product/compass")
    # Ensure /product/ui-pip empty property & J522 product-id & builtin-mics=4
    nodes["/product"]["ui-pip"] = b""
    nodes["/product"]["product-id"] = J522_PRODUCT_ID
    nodes["/product"]["builtin-mics"] = struct.pack("<I", 4)

    # Ensure /arm-io/wlan & /arm-io/bluetooth have local-mac-address
    if "/arm-io" in nodes:
        if "/arm-io/wlan" not in nodes:
            nodes["/arm-io/wlan"] = {
                "name": b"wlan\0",
                "compatible": b"qcom,wcn7850-wlan\0",
                "device_type": b"wlan\0",
                "local-mac-address": wifi_mac,
            }
            child_map["/arm-io/wlan"] = []
            child_map["/arm-io"].append("/arm-io/wlan")
        else:
            nodes["/arm-io/wlan"]["local-mac-address"] = wifi_mac
        if "/arm-io/bluetooth" not in nodes:
            nodes["/arm-io/bluetooth"] = {
                "name": b"bluetooth\0",
                "compatible": b"qcom,wcn7850-bt\0",
                "device_type": b"bluetooth\0",
                "transport-encoding": struct.pack("<I", 1),
                "transport-speed": struct.pack("<I", 3000000),
                "local-mac-address": bt_mac,
            }
            child_map["/arm-io/bluetooth"] = []
            child_map["/arm-io"].append("/arm-io/bluetooth")
        else:
            nodes["/arm-io/bluetooth"]["local-mac-address"] = bt_mac

    def emit(path: str) -> bytes:
        props = nodes[path]
        kids = child_map[path]
        out = bytearray(struct.pack("<II", len(props), len(kids)))
        for k, v in props.items():
            out.extend(_adt_prop(k, v))
        for ch in kids:
            out.extend(emit(ch))
        return bytes(out)

    rebuilt = emit("")
    check_nodes, _ = parse_tree(rebuilt)
    assert check_nodes["/chosen"]["dram-base"] == struct.pack("<Q", HIGH_BASE)
    assert check_nodes["/chosen"]["dram-size"] == struct.pack("<Q", dram_bank)
    assert check_nodes["/chosen"]["darwinboot-memory-size"] == struct.pack("<Q", window_bytes)
    assert check_nodes["/product"]["model"] == b"J820AP\0"
    assert check_nodes["/product"]["product-id"] == J522_PRODUCT_ID
    assert check_nodes["/product"]["ui-pip"] == b""
    assert check_nodes["/product/audio"]["acoustic-id"] == struct.pack("<I", 2029)
    assert check_nodes["/product/compass"]["name"] == b"compass\0"
    assert check_nodes["/arm-io/wlan"]["local-mac-address"] == wifi_mac
    assert check_nodes["/arm-io/bluetooth"]["local-mac-address"] == bt_mac
    return rebuilt


def build_adt(
    hw_dtb: Path,
    sensor_blob: bytes,
    bt_rampatch: bytes,
    bt_nvm: bytes,
    chip_id: str,
    serial_num: str,
    wifi_mac: bytes,
    bt_mac: bytes,
    window_bytes: int,
    stamp_utc: int,
) -> bytes:
    sys.path.insert(0, str(WORKSPACE / "upstream/UniXNU/scripts"))
    from unixnu import devicetree

    dram_bank = HIGH_OLD_LEN if window_bytes == WINDOW_4G else HIGH_NEW_LEN
    max_vnodes = 32768 if window_bytes == WINDOW_4G else 65536
    comp_limit = 0 if window_bytes == WINDOW_4G else 524288

    board_cfg = {
        "payload": {
            "dram_size": "0x80000000",
            "adt": {
                "chip_id": "8142",
                "owned_memory_size": hex(WINDOW_4G),
                "packed_data_ramdisk": True,
                "persistent_data": True,
                "unique_chip_id": "required",
                "root_match_volume_uuid": "2F8E6EED-68D5-4261-B8A3-12571BAA2DD4",
            },
        },
        "adt": {
            "root": {
                "string": {
                    "model": "iPad17,3",
                    "model-number": "MDYK4",
                    "region-info": "LL/A",
                    "regulatory-model-number": "A3360",
                    "target-type": "J820",
                    "target-sub-type": "J820AP",
                    "compatible": "J820AP",
                    "serial-number": serial_num,
                },
            },
            "chosen": {
                "string": {
                    "osenvironment": "main",
                    "crypto-hash-method": "sha2-384",
                },
                "u32": {
                    "kernel-ctrr-to-be-enabled": 0,
                    "board-id": 12,
                    "security-domain": 1,
                    "certificate-production-status": 0,
                    "effective-production-status-ap": 0,
                    "certificate-security-mode": 1,
                    "effective-security-mode-sep": 1,
                    "amfi-only-platform-code": 1,
                    "display-scale": 2,
                    "display-rotation": 270,
                    "opd2404-utc": stamp_utc,
                },
                "bytes": {
                    "cai-sensor-registry": sensor_blob.hex(),
                    "mac-address-wifi0": wifi_mac.hex(),
                    "mac-address-bluetooth0": bt_mac.hex(),
                    "opd2404-bt-rampatch": bt_rampatch.hex(),
                    "opd2404-bt-nvm": bt_nvm.hex(),
                },
            },
            "product": {
                "string": {
                    "model": "J820AP",
                    "product-name": "iPad Pro 13-inch (M5)",
                    "product-description": "iPad Pro 13-inch (M5)",
                    "model-number": "A3360",
                    "artwork-device-idiom": "pad",
                    "artwork-display-gamut": "sRGB",
                    "graphics-featureset-class": "APPLE10",
                    "graphics-featureset-fallbacks": "APPLE9:APPLE8:APPLE7:APPLE6:APPLE5:APPLE4:APPLE3:APPLE3v1:APPLE2:APPLE1:GLES2,0",
                },
                "u32": {
                    "artwork-device-subtype": 2752,
                    "artwork-scale-factor": 2,
                    "device-perf-memory-class": 8,
                    "thin-bezel": 1,
                    "udid-version": 2,
                    "builtin-mics": 4,
                },
            },
            "defaults": {
                "u32": {
                    "opd2404-panel-120hz": 1,
                    "opd2404-dpu-vblank": 1,
                    "opd2404-dpu-scanout": 2,
                    "opd2404-gpu-stock-dvfs": 1,
                    "opd2404-gpu-average-bw": 1,
                    "opd2404-pogo-keyboard": 1,
                    "sleep-disabled": 1,
                    "vmm-present": 1,
                    "kern.maxvnodes": max_vnodes,
                    "kern.vm_compression_limit": comp_limit,
                },
            },
            "buttons": {
                "string": {"compatible": "buttons", "device_type": "buttons"},
                "strings": {"button-names": ["hold", "voldown", "volup"]},
                "u32": {"home-button-type": 2},
            },
        },
        "firmware": {"config": "caihong"},
        "bootimg": {"image": {"ramdisk_compression": "uefi-chunks", "ramdisk_max_bytes": 199229440}},
    }

    raw_adt = devicetree.generate(
        hw_dtb, board_cfg,
        unique_chip_id=chip_id,
        data=True, trust=True, addon=True, root_policies=True,
    )
    return _inject_adt_children(raw_adt, wifi_mac, bt_mac, dram_bank, window_bytes)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--tree", type=Path, default=TREE_DEFAULT)
    ap.add_argument("--out", type=Path, default=OUT_DEFAULT)
    ap.add_argument("--ipsw-cache", type=Path, default=WORKSPACE / "build/ipsw/24A446")
    ap.add_argument("--metal-bundle", type=Path, default=WORKSPACE / "build/metal-arm64e-ios27.0/out/NativeAdrenoMetal.bundle")
    ap.add_argument("--hal-bundle", type=Path, default=WORKSPACE / "build/hal-24A446/ShengAudio.driver")
    ap.add_argument("--appsync-dir", type=Path, default=WORKSPACE / "build/appsync-24A446")
    ap.add_argument("--extras-dir", type=Path, default=WORKSPACE / "build/extras-24A446")
    ap.add_argument("--memory-profile", choices=("auto", "4.75g", "12.95g", "all"), default="auto",
                    help="auto = build 4.75g always, plus 12.95g as primary boot.img if SILICIUM_UEFI_R5_13G.fd is present")
    ap.add_argument("--data-reset", type=int, choices=(0, 1, 2), default=0,
                    help="Append data-reset=1 (erase+skip Hello) or data-reset=2 (erase+show Hello) to default entry for first install")
    args = ap.parse_args()

    os.environ["PATH"] = f"{WORKSPACE / 'build/tools'}:{os.environ.get('PATH', '')}"
    sys.path.insert(0, str(WORKSPACE / "upstream/UniXNU/scripts"))
    from unixnu import bootimg, payload, ramdisk, runtime

    tree = args.tree.resolve()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)

    kernel_src = out / "kernel.macho"
    data_seed = out / "data-24A446.dbr"
    root_policies = out / "root-policies.bin"
    sensor_reg = out / "sensor-registry.bin"
    fd_4g = find_fw("firmware/uefi/SILICIUM_UEFI.fd")
    fd_13g = find_fw("firmware/uefi/SILICIUM_UEFI_R5_13G.fd")
    dtb_boot = find_fw("firmware/uefi/caihong.dtb")
    bt_rampatch_p = find_fw("firmware/bluetooth/hmtbtfw20.tlv")
    bt_nvm_p = find_fw("firmware/bluetooth/hmtnv20.bin")

    for p in (kernel_src, data_seed, root_policies, sensor_reg, fd_4g, dtb_boot, bt_rampatch_p, bt_nvm_p, DTS_HW):
        if p is None or not p.is_file():
            raise SystemExit(f"Missing required packing input: {p}")

    # Verify Data seed UUID in kernel & RootPolicies header
    seed_id = runtime.seed_uuid(tree, data_seed)
    assert seed_id.encode() in kernel_src.read_bytes(), f"Data seed UUID {seed_id} not embedded in {kernel_src}"
    assert int.from_bytes(data_seed.read_bytes()[16:24], "little") == 64 << 30
    pol_hdr = root_policies.read_bytes()[:32]
    assert pol_hdr[:8] == b"VROOTB01" and int.from_bytes(pol_hdr[24:32], "little") == root_policies.stat().st_size
    sensor_blob = sensor_reg.read_bytes()
    assert len(sensor_blob) == 152846

    # 1. Build gpuaddon.bin + trustcache.bundle
    addon_path = out / "gpuaddon.bin"
    _, cdhashes = build_gpuaddon(
        addon_path,
        args.metal_bundle.resolve(),
        args.hal_bundle.resolve(),
        args.appsync_dir.resolve(),
        args.extras_dir.resolve(),
    )
    trust_path = out / "trustcache.bundle"
    build_trustcache_bundle(args.ipsw_cache.resolve(), cdhashes, trust_path)

    # 2. Build kernel boot args & seal kernel.macho
    kargs = list(R5_KERNEL_ARGS)
    if args.data_reset in (1, 2):
        kargs.append(f"data-reset={args.data_reset}")
    cmdline = payload.check_args(kargs)
    print(f"Kernel args ({len(cmdline)}/1000 B): {cmdline}")

    work = out / "pack-work"
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    hw_dtb = work / "hardware.dtb"
    sp.run(["dtc", "-I", "dts", "-O", "dtb", "-o", str(hw_dtb), str(DTS_HW)], check=True)

    staged_kernel = work / "kernel.macho"
    shutil.copyfile(kernel_src, staged_kernel)
    env_seal = dict(os.environ, UNIXNU_XNU_ARCH="arm64e", UNIXNU_IOS_VERSION="27.0", UNIXNU_UEFI=str(UEFI_DIR))
    sp.run([
        sys.executable, "-B", str(tree / "scripts/seal-source-crypto-kernel.py"),
        str(staged_kernel), "--kernel-args", f"{cmdline} data-reset=1 data-reset=2",
    ], cwd=str(tree), env=env_seal, check=True)
    hmac_json = staged_kernel.with_suffix(".macho.crypto-hmac.json")

    # 3. Resolve per-user device identity & calendar seed
    chip_id = resolve_chip_id()
    serial_num = os.environ.get("OPD_SERIAL_NUMBER", "OPD240400001").strip()[:16]
    wifi_mac = resolve_mac("OPD_WIFI_MAC", b"opd2404-wifi-", chip_id)
    bt_mac = resolve_mac("OPD_BT_MAC", b"opd2404-bt-", chip_id)
    now_utc = int(time.time())
    epoch_env = os.environ.get("SOURCE_DATE_EPOCH")
    stamp_utc = int(epoch_env) if epoch_env else now_utc
    if not (1767225600 <= stamp_utc < 4102444800):
        stamp_utc = 1798732800

    # Determine which memory profiles to pack
    profiles: list[tuple[str, Path, int, str]] = []
    if args.memory_profile == "4.75g":
        profiles.append(("boot.img", fd_4g, WINDOW_4G, "r5-integrated-4.75g-j522"))
    elif args.memory_profile == "12.95g":
        if not fd_13g:
            raise SystemExit("12.95g profile requires firmware/uefi/SILICIUM_UEFI_R5_13G.fd (see board/uefi/r5-13g/README.md)")
        profiles.append(("boot.img", fd_13g, WINDOW_13G, "r5-integrated-12.9521484375g-j522"))
    elif args.memory_profile == "all":
        profiles.append(("boot-4.75g.img", fd_4g, WINDOW_4G, "r5-integrated-4.75g-j522"))
        if fd_13g:
            profiles.append(("boot.img", fd_13g, WINDOW_13G, "r5-integrated-12.9521484375g-j522"))
            profiles.append(("boot-trial-12.9526g.img", fd_13g, WINDOW_TRIAL, "r5-integrated-trial-12.95263671875g-j522"))
    else:  # auto
        if fd_13g:
            profiles.append(("boot.img", fd_13g, WINDOW_13G, "r5-integrated-12.9521484375g-j522"))
            profiles.append(("boot-4.75g.img", fd_4g, WINDOW_4G, "r5-integrated-4.75g-j522"))
        else:
            profiles.append(("boot.img", fd_4g, WINDOW_4G, "r5-integrated-4.75g-j522"))

    bt_rampatch = bt_rampatch_p.read_bytes()
    bt_nvm = bt_nvm_p.read_bytes()
    results = []

    for img_name, fd_path, win_bytes, prof_label in profiles:
        pwork = work / prof_label
        stage = pwork / "stage"
        payloads = stage / "EFI/UniXNU/Payloads"
        payloads.mkdir(parents=True)

        adt_bytes = build_adt(
            hw_dtb, sensor_blob, bt_rampatch, bt_nvm,
            chip_id, serial_num, wifi_mac, bt_mac, win_bytes, stamp_utc,
        )
        shutil.copyfile(staged_kernel, payloads / "kernel.macho")
        shutil.copyfile(hmac_json, payloads / "kernel.macho.crypto-hmac.json")
        (payloads / "kernel.macho.adt").write_bytes(adt_bytes)
        shutil.copyfile(trust_path, payloads / "kernel.macho.trustcache")
        shutil.copyfile(addon_path, payloads / "kernel.macho.gpuaddon")
        shutil.copyfile(root_policies, payloads / "kernel.macho.vroot")
        shutil.copyfile(data_seed, payloads / "scratch-data.img")

        unixnu_toml = (
            'version = 1\n'
            '[boot]\n'
            'timeout = 3\n'
            'default = "xnu"\n'
            '[kits]\n'
            'autoload = false\n'
            '[[entry]]\n'
            'id = "xnu"\n'
            f'title = "iPadOS 27.0.1 ({win_bytes / (1<<30):.2f} GiB)"\n'
            'type = "xnu"\n'
            'path = "Payloads/kernel.macho"\n'
            'initrd = "Payloads/scratch-data.img"\n'
            f'args = "{cmdline}"\n'
            '[[entry]]\n'
            'id = "install"\n'
            'title = "Install and boot"\n'
            'confirm = "ERASE all iPadOS user data and install again?"\n'
            'confirm_titles = ["Erase Data, skip Hello, boot", "Erase Data, show Hello, boot"]\n'
            'confirm_args = ["data-reset=1", "data-reset=2"]\n'
            'type = "xnu"\n'
            'path = "Payloads/kernel.macho"\n'
            'initrd = "Payloads/scratch-data.img"\n'
            f'args = "{cmdline}"\n'
            '[[entry]]\n'
            'id = "reset"\n'
            'title = "Restart"\n'
            'type = "action"\n'
            'action = "reset"\n'
            '[[entry]]\n'
            'id = "shutdown"\n'
            'title = "Power off"\n'
            'type = "action"\n'
            'action = "shutdown"\n'
        )
        (stage / "EFI/UniXNU/unixnu.toml").write_text(unixnu_toml)
        for p in [stage, *stage.rglob("*")]:
            os.utime(p, (315532800, 315532800))

        staged_bytes = sum(p.stat().st_size for p in stage.rglob("*") if p.is_file())
        size_mib = max(176, ((staged_bytes + 16 * 1024 * 1024) // (1024 * 1024) + 7) & ~7)
        fat_path = pwork / "payload.img"
        payload.write_volume(stage, fat_path, "CAIHONGESP", size_mib)

        # Verify FAT readback
        def mget(rel: str) -> bytes:
            return sp.check_output(["mtype", "-i", str(fat_path), "::/EFI/UniXNU/" + rel])

        cfg_read = tomllib.loads(mget("unixnu.toml").decode())
        assert cfg_read["boot"]["default"] == "xnu" and cfg_read["entry"][0]["args"] == cmdline
        for fn, src_p in (
            ("Payloads/kernel.macho", staged_kernel),
            ("Payloads/kernel.macho.adt", payloads / "kernel.macho.adt"),
            ("Payloads/kernel.macho.trustcache", trust_path),
            ("Payloads/kernel.macho.gpuaddon", addon_path),
            ("Payloads/kernel.macho.vroot", root_policies),
            ("Payloads/scratch-data.img", data_seed),
        ):
            assert sha256_bytes(mget(fn)) == sha256_file(src_p), f"FAT readback mismatch: {fn}"

        # Pack Android boot.img + TianoDecompress round-trip check
        boot_cfg = {
            "firmware": {"config": "caihong"},
            "bootimg": {"image": {"ramdisk_compression": "uefi-chunks", "ramdisk_max_bytes": 199229440}},
        }
        ctx = SimpleNamespace(board=boot_cfg, work=pwork, tree=tree)
        boot_out = out / img_name
        bootimg.build(ctx, UEFI_DIR, fd_path, dtb_boot, ramdisk=fat_path, output=boot_out)

        raw_boot = boot_out.read_bytes()
        k_sz, _, r_sz, _, _, _, _, page = struct.unpack_from("<8I", raw_boot, 8)
        r_off = page * (1 + -(-k_sz // page))
        packed_rd = pwork / "verify-rd.packed"
        decoded_rd = pwork / "verify-rd.fat"
        packed_rd.write_bytes(raw_boot[r_off : r_off + r_sz])
        ramdisk.decode(packed_rd, decoded_rd, UEFI_DIR, tree)
        assert sha256_file(decoded_rd) == sha256_file(fat_path), f"Round-trip ramdisk mismatch for {img_name}"

        results.append({
            "image": img_name,
            "profile": prof_label,
            "window_gib": round(win_bytes / float(1 << 30), 6),
            "bytes": boot_out.stat().st_size,
            "sha256": sha256_file(boot_out),
            "fd": fd_path.name,
            "payload_mib": size_mib,
        })
        print(f"SUCCESS: {boot_out} ({boot_out.stat().st_size:,} B, RAM={win_bytes / (1<<30):.3f} GiB, sha256={results[-1]['sha256'][:16]})", flush=True)

    manifest = {
        "device": "OPD2404",
        "os": "iPadOS 27.0.1 (24A446)",
        "target": "iPad17,3 / J820AP (J522 product-id)",
        "arch": "arm64e (native 16 KiB)",
        "darwin": "25.5.0 / xnu-12377.121.6",
        "data_volume_uuid": seed_id,
        "kernel_args": cmdline,
        "addon_bytes": addon_path.stat().st_size,
        "addon_free_bytes": ADDON_LIMIT - addon_path.stat().st_size,
        "images": results,
    }
    (out / "release-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    shutil.rmtree(work, ignore_errors=True)
    print(f"PASS release manifest -> {out / 'release-manifest.json'}")


if __name__ == "__main__":
    main()
