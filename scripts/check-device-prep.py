#!/usr/bin/env python3
"""Verify user-supplied OPD2404 proprietary firmware, Apple IPSW, and device identity env vars.

Runs strictly read-only on host. Validates all files pinned in firmware/*/manifest.json
and checks Apple's iPadOS 18.6.2 (22G100) IPSW before starting a build.
"""
import argparse
import hashlib
import json
import os
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FW_ROOT = ROOT / "firmware"
IPSW_DEFAULT = ROOT / "ipsw" / "iPad_Pro_M4_18.6.2_22G100_Restore.ipsw"

# Legacy fallback paths supported seamlessly by the build scripts
LEGACY_FALLBACKS = {
    "uefi/SILICIUM_UEFI.fd": "board/firmware/SILICIUM_UEFI.fd",
    "uefi/caihong.dtb": "board/firmware/caihong.dtb",
    "pad-info/live.dtb": "board/pad-info/live.dtb",
    "pad-info/vpu33_4v.mbn": "board/pad-info/vpu33_4v.mbn",
    "adreno/gen70900_aqe.fw": "board/firmware/adreno/gen70900_aqe.fw",
    "adreno/gen70900_sqe.fw": "board/firmware/adreno/gen70900_sqe.fw",
    "adreno/gen70900_zap.mbn": "board/firmware/adreno/gen70900_zap.mbn",
    "adreno/gmu_gen70900.bin": "board/firmware/adreno/gmu_gen70900.bin",
    "novatek/caihong_nt36532_csot.bin": "board/firmware/novatek/caihong_nt36532_csot.bin",
    "bluetooth/hmtbtfw20.tlv": "board/radio-firmware/radio-firmware/bluetooth/hmtbtfw20.tlv",
    "bluetooth/hmtnv20.bin": "board/radio-firmware/radio-firmware/bluetooth/hmtnv20.bin",
    "wcn7850/amss.bin": "board/firmware/firmware/ath12k/WCN7850/hw2.0/amss.bin",
    "wcn7850/m3.bin": "board/firmware/firmware/ath12k/WCN7850/hw2.0/m3.bin",
    "wcn7850/regdb.bin": "board/firmware/firmware/ath12k/WCN7850/hw2.0/regdb.bin",
    "wcn7850/bdwlan.elf": "board/firmware/firmware/ath12k/WCN7850/hw2.0/bdwlan.elf",
}


def sha256_file(path: Path) -> str:
    with path.open("rb") as fp:
        return hashlib.file_digest(fp, "sha256").hexdigest()


def locate_fw(rel: str) -> Path | None:
    cand = FW_ROOT / rel
    if cand.is_file():
        return cand
    legacy = LEGACY_FALLBACKS.get(rel)
    if legacy and (ROOT / legacy).is_file():
        return ROOT / legacy
    return None


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--ipsw", type=Path, default=IPSW_DEFAULT, help="Path to iPad_Pro_M4_18.6.2_22G100_Restore.ipsw")
    ap.add_argument("--strict-hash", action="store_true", help="Fail if firmware SHA-256 differs from reference ColorOS 14.1 dump")
    args = ap.parse_args()

    print("=== OPD2404 iPadOS 18.6.2 (22G100) Device & Input Preparation Check ===")
    missing = 0
    mismatched = 0

    for manifest_path in sorted(FW_ROOT.glob("*/manifest.json")):
        data = json.loads(manifest_path.read_text(encoding="utf-8"))
        for entry in data["files"]:
            rel = entry["path"]
            found = locate_fw(rel)
            if not found:
                print(f"  [MISS] firmware/{rel}  ({entry['description']})")
                missing += 1
                continue
            digest = sha256_file(found)
            if digest == entry["sha256"]:
                print(f"  [OK]   firmware/{rel}  ({found.stat().st_size:,} B)")
            else:
                tag = "FAIL" if args.strict_hash else "WARN"
                print(f"  [{tag}] firmware/{rel}  sha256={digest[:16]}... != reference {entry['sha256'][:16]}...")
                if args.strict_hash:
                    mismatched += 1

    print("\n=== Apple IPSW Check ===")
    if args.ipsw.is_file():
        print(f"  [OK]   IPSW -> {args.ipsw} ({args.ipsw.stat().st_size / (1024**3):.2f} GiB)")
    else:
        print(f"  [MISS] IPSW -> {args.ipsw}")
        print("         Download official iPad_Pro_M4_18.6.2_22G100_Restore.ipsw from Apple and place it there.")
        missing += 1

    print("\n=== Device Identity Environment (Optional, Safe Defaults Used If Unset) ===")
    chip_id = os.environ.get("UNIXNU_UNIQUE_CHIP_ID", "").strip()
    serial = os.environ.get("OPD_SERIAL_NUMBER", "").strip()
    wifi_mac = os.environ.get("OPD_WIFI_MAC", "").strip()
    bt_mac = os.environ.get("OPD_BT_MAC", "").strip()
    print(f"  UNIXNU_UNIQUE_CHIP_ID = {chip_id or '(unset -> default 00000001)'}")
    print(f"  OPD_SERIAL_NUMBER     = {serial or '(unset -> default OPD240400001)'}")
    print(f"  OPD_WIFI_MAC          = {wifi_mac or '(unset -> locally-administered MAC derived from chip ID)'}")
    print(f"  OPD_BT_MAC            = {bt_mac or '(unset -> locally-administered MAC derived from chip ID)'}")
    for name, val in (("OPD_WIFI_MAC", wifi_mac), ("OPD_BT_MAC", bt_mac)):
        if val and not re.fullmatch(r"[0-9a-fA-F]{12}|([0-9a-fA-F]{2}[:-]){5}[0-9a-fA-F]{2}", val):
            print(f"  [FAIL] {name} format invalid (expected 12 hex digits or XX:XX:XX:XX:XX:XX)")
            mismatched += 1

    print("")
    if missing == 0 and mismatched == 0:
        print("PASS: All required device firmware and IPSW inputs are ready!")
        return 0
    print(f"NOT READY: missing={missing}, invalid={mismatched}. See firmware/README.md for extraction instructions.")
    return 1


if __name__ == "__main__":
    sys.exit(main())
