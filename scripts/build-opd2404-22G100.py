#!/usr/bin/env python3
"""Unified clean-build orchestrator for OPD2404 (OnePlus Pad Pro / SM8650) iPadOS 18.6.2 (22G100).

Host-only build script; NEVER flashes or writes to any connected device.

Typical flow after `git clone` + preparing firmware/ and ipsw/:
  1. ./env-check.sh
  2. python3 scripts/check-device-prep.py
  3. python3 scripts/build-opd2404-22G100.py --stage awdl
  4. python3 scripts/build-opd2404-22G100.py --stage metal
  5. python3 scripts/build-opd2404-22G100.py --stage hal
  6. python3 scripts/build-opd2404-22G100.py --stage xnu-base --ipsw ipsw/iPad_Pro_M4_18.6.2_22G100_Restore.ipsw
  7. python3 scripts/build-opd2404-22G100.py --stage rebuild --build 041 --rtc-anchor COUNTER,UTC
"""
import argparse
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
IPSW_DEFAULT = ROOT / "ipsw" / "iPad_Pro_M4_18.6.2_22G100_Restore.ipsw"


def run(cmd: list[str], *, cwd: Path = ROOT, env: dict | None = None, dry_run: bool = False) -> None:
    printable = " ".join(str(c) for c in cmd)
    print(f">>> [{cwd.relative_to(ROOT) if cwd != ROOT else '.'}] {printable}", flush=True)
    if dry_run:
        return
    merged_env = os.environ.copy()
    if env:
        merged_env.update(env)
    subprocess.run([str(c) for c in cmd], cwd=str(cwd), env=merged_env, check=True)


def stage_check(args: argparse.Namespace) -> None:
    run(["bash", str(ROOT / "env-check.sh")], dry_run=args.dry_run)
    cmd = [sys.executable, "-B", str(ROOT / "scripts/check-device-prep.py"), "--ipsw", str(args.ipsw)]
    if args.strict_hash:
        cmd.append("--strict-hash")
    run(cmd, dry_run=args.dry_run)


def stage_awdl(args: argparse.Namespace) -> None:
    run([
        sys.executable, "-B", str(ROOT / "tools/build_ath12k_awdl_portable.py"),
        "--arch", "arm64e", "--ios-version", "18.6.2",
    ], dry_run=args.dry_run)


def stage_metal(args: argparse.Namespace) -> None:
    cmd = [
        sys.executable, "-B", str(ROOT / "metal/build_metal_portable.py"),
        "--arch", "arm64e", "--ios-version", "18.6",
    ]
    if args.rust_toolchain:
        cmd += ["--rust-toolchain", args.rust_toolchain]
    run(cmd, dry_run=args.dry_run)


def stage_hal(args: argparse.Namespace) -> None:
    out_dir = ROOT / "build/hal-22G100"
    env = {
        "OPD_SERVICES_009": "1",
        "OPD_RECOVERY_010": "1",
        "OPD_COMPOSITE_011": "1",
        "OPD_INPUT_SOURCE_014": "1",
        "OPD_MIC_015": "1",
    }
    run([
        sys.executable, "-B", str(ROOT / "board/device/scripts/build-sheng-audio-hal.py"),
        str(out_dir), "--opd2404-22G100",
    ], env=env, dry_run=args.dry_run)


def stage_appsync(args: argparse.Namespace) -> None:
    dmg = ROOT / "build/ipsw/22G100/043-18695-102.dmg"
    if not args.dry_run and not dmg.is_file():
        raise SystemExit(
            f"Missing decrypted OS DMG: {dmg}\n"
            "Run `--stage xnu-base` first to extract and decrypt the 22G100 IPSW OS volume."
        )
    run([
        sys.executable, "-B", str(ROOT / "board/device/scripts/build-opd2404-appsync-22G100.py"),
        "--dmg", str(dmg),
        "--output", str(ROOT / "build/appsync-22G100"),
    ], dry_run=args.dry_run)


def stage_xnu_base(args: argparse.Namespace) -> None:
    if not args.dry_run and not args.ipsw.is_file():
        raise SystemExit(f"Missing Apple IPSW: {args.ipsw}")
    unixnu_cli = ROOT / "upstream/UniXNU/unixnu"
    out_dir = ROOT / "build/unixnu-out"
    # 1. Fetch pinned Darwin 24.6.0 open-source feeds and prepare XNU build tree + IPSW artifacts
    run([
        str(unixnu_cli), "build", "boot",
        "-D", str(ROOT / "board/device"),
        "--os", "ipados-18.6.2-22G100",
        "--ipsw", str(args.ipsw),
        "--out", str(out_dir),
    ], cwd=ROOT / "upstream/UniXNU", dry_run=args.dry_run)


def stage_userdata(args: argparse.Namespace) -> None:
    if not args.dry_run and not args.ipsw.is_file():
        raise SystemExit(f"Missing Apple IPSW: {args.ipsw}")
    unixnu_cli = ROOT / "upstream/UniXNU/unixnu"
    out_dir = ROOT / "build/unixnu-out"
    run([
        str(unixnu_cli), "build", "userdata",
        "-D", str(ROOT / "board/device"),
        "--os", "ipados-18.6.2-22G100",
        "--ipsw", str(args.ipsw),
        "--out", str(out_dir),
    ], cwd=ROOT / "upstream/UniXNU", dry_run=args.dry_run)


def stage_rebuild(args: argparse.Namespace) -> None:
    if not args.rtc_anchor:
        raise SystemExit(
            "Build 010..041 requires `--rtc-anchor COUNTER,UTC` measured from your own OPD2404 tablet.\n"
            "Example: --rtc-anchor 123456,1798400000"
        )
    cmd = [
        sys.executable, "-Bu", str(ROOT / "board/device/scripts/rebuild-opd2404-22G100-007.py"),
        "--build", args.build,
        "--rtc-anchor", args.rtc_anchor,
        "--skip-baseline-boot-hash",
    ]
    if args.baseline_dir:
        cmd += ["--baseline-dir", str(args.baseline_dir)]
    run(cmd, env={"OPD_SKIP_BASELINE_BOOT_HASH": "1"}, dry_run=args.dry_run)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument(
        "--stage",
        choices=("check", "awdl", "metal", "hal", "appsync", "xnu-base", "userdata", "rebuild", "all"),
        default="check",
        help="Pipeline stage to execute (default: check)",
    )
    ap.add_argument("--ipsw", type=Path, default=IPSW_DEFAULT, help="Path to iPad_Pro_M4_18.6.2_22G100_Restore.ipsw")
    ap.add_argument("--build", default="041", help="Target rebuild profile for `--stage rebuild/all` (default: 041)")
    ap.add_argument("--rtc-anchor", default="", help="Measured COUNTER,UTC pair from your tablet for builds 010..041")
    ap.add_argument("--baseline-dir", type=Path, default=None, help="Override baseline release directory")
    ap.add_argument("--rust-toolchain", default="", help="Optional Rust toolchain name for NativeMetal (e.g. nightly)")
    ap.add_argument("--strict-hash", action="store_true", help="Enforce exact ColorOS 14.1 firmware SHA-256 match")
    ap.add_argument("--dry-run", action="store_true", help="Print commands without executing them")
    args = ap.parse_args()

    dispatch = {
        "check": [stage_check],
        "awdl": [stage_awdl],
        "metal": [stage_metal],
        "hal": [stage_hal],
        "appsync": [stage_appsync],
        "xnu-base": [stage_xnu_base],
        "userdata": [stage_userdata],
        "rebuild": [stage_rebuild],
        "all": [stage_check, stage_awdl, stage_metal, stage_hal, stage_xnu_base, stage_appsync, stage_rebuild],
    }
    for fn in dispatch[args.stage]:
        fn(args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
