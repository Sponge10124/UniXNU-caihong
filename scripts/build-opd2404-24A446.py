#!/usr/bin/env python3
"""Unified clean-clone build orchestrator for OPD2404 (OnePlus Pad Pro / SM8650) iPadOS 27.0.1 (24A446, R5).

Host-only build script; NEVER flashes or writes to any connected device.

Clean-clone build order after preparing firmware/ and ipsw/:
  1. python3 scripts/build-opd2404-24A446.py --stage check
  2. python3 scripts/build-opd2404-24A446.py --stage ipsw
  3. python3 scripts/build-opd2404-24A446.py --stage awdl
  4. python3 scripts/build-opd2404-24A446.py --stage metal
  5. python3 scripts/build-opd2404-24A446.py --stage hal
  6. python3 scripts/build-opd2404-24A446.py --stage userdata   (optionally --unixnu-size 0x...)
  7. python3 scripts/build-opd2404-24A446.py --stage xnu-base
  8. python3 scripts/build-opd2404-24A446.py --stage kernel
  9. python3 scripts/build-opd2404-24A446.py --stage appsync
 10. python3 scripts/build-opd2404-24A446.py --stage extras
 11. python3 scripts/build-opd2404-24A446.py --stage pack       (optionally --data-reset 2)

Or run everything in one command:
  python3 scripts/build-opd2404-24A446.py --stage all
"""
import argparse
import contextlib
import hashlib
import json
import os
import plistlib
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
IPSW_DEFAULT = ROOT / "ipsw" / "iPad17,1,iPad17,2,iPad17,3,iPad17,4_27.0.1_24A446_Restore.ipsw"
OS_PROFILE = "ipados-27.0.1-24A446"
DEFCONFIG = "opd2404_ipados_defconfig"
KERNELCACHE_SHA256 = "38e6d9fa5f789b8228f4617ef4c6d2a3fd8ab564abdc9b62920f1db53fc1780a"
OS_DMG_NAME = "043-68950-668.dmg"
SYS_DMG_NAME = "043-69086-713.dmg"
APP_DMG_NAME = "043-69297-793.dmg"
OS_IMAGE_SHA256 = "8a12cdad43f8f0d33dadcf01a800a560222baf40c05f71374c460ba57ba3a739"
SYS_IMAGE_SHA256 = "d5b4873d35c85f96eaafaa31c59602b485afe33b5067eff1af67ba31204cdb4a"
APP_DMG_SHA256 = "37f1a44e69120d0a1bab947bb4d69714e2e0dcfb9a8d75c13b71df336463a408"


def sha256_file(path: Path) -> str:
    with path.open("rb") as fp:
        return hashlib.file_digest(fp, "sha256").hexdigest()


def run(cmd: list, *, cwd: Path = ROOT, env: dict | None = None, dry_run: bool = False) -> None:
    printable = " ".join(str(c) for c in cmd)
    rel = "." if cwd == ROOT else str(cwd.relative_to(ROOT))
    print(f">>> [{rel}] {printable}", flush=True)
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


def stage_ipsw(args: argparse.Namespace) -> None:
    """Extract & verify 24A446 kernelcache, DeviceTree, trustcaches, and OS/SystemOS/App DMGs."""
    dest = args.ipsw_cache.resolve()
    print(f">>> [ipsw] Extracting 24A446 artifacts from {args.ipsw} -> {dest}", flush=True)
    if args.dry_run:
        return
    if not args.ipsw.is_file():
        raise SystemExit(f"Missing Apple IPSW: {args.ipsw}")
    dest.mkdir(parents=True, exist_ok=True)
    sys.path.insert(0, str(ROOT / "upstream/UniXNU/scripts"))
    from unixnu import ipsw as uipsw

    with zipfile.ZipFile(args.ipsw, "r") as zf:
        bm = plistlib.loads(zf.read("BuildManifest.plist"))
        ident = next(
            b for b in bm["BuildIdentities"]
            if b.get("Info", {}).get("DeviceClass", "").lower() == "j820ap"
        )
        manifest = ident["Manifest"]

        # 1. DeviceTree.j820ap.im4p
        dt_rel = manifest["DeviceTree"]["Info"]["Path"]
        dt_dst = dest / Path(dt_rel).name
        if not dt_dst.is_file():
            dt_dst.write_bytes(zf.read(dt_rel))
        print(f"  [OK] {dt_dst.name} ({dt_dst.stat().st_size:,} B)")

        # 2. KernelCache -> kernelcache.decompressed (arm64e)
        kc_rel = manifest["KernelCache"]["Info"]["Path"]
        kc_out = dest / "kernelcache.decompressed"
        if not kc_out.is_file() or sha256_file(kc_out) != KERNELCACHE_SHA256:
            with tempfile.TemporaryDirectory(prefix="kc-24a446-") as tmp:
                tp = Path(tmp)
                lzfse = tp / "kc.lzfse"
                fat = tp / "kc.fat"
                lzfse.write_bytes(uipsw.im4p_payload(zf.read(kc_rel)))
                subprocess.run(
                    ["/usr/bin/compression_tool", "-decode", "-a", "lzfse", "-i", str(lzfse), "-o", str(fat)],
                    check=True,
                )
                magic = fat.read_bytes()[:4]
                if magic in (b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca"):
                    subprocess.run(["xcrun", "lipo", str(fat), "-thin", "arm64e", "-output", str(kc_out)], check=True)
                else:
                    shutil.copyfile(fat, kc_out)
            assert sha256_file(kc_out) == KERNELCACHE_SHA256, "kernelcache.decompressed SHA-256 mismatch"
        print(f"  [OK] {kc_out.name} ({kc_out.stat().st_size:,} B)")

        # 3. TrustCaches (Static, SystemOS, App)
        for key in ("StaticTrustCache", "Cryptex1,SystemTrustCache", "Cryptex1,AppTrustCache"):
            tc_rel = manifest[key]["Info"]["Path"]
            tc_dst = dest / Path(tc_rel).name
            if not tc_dst.is_file():
                tc_dst.write_bytes(zf.read(tc_rel))
            print(f"  [OK] {tc_dst.name} ({tc_dst.stat().st_size:,} B)")

        # 4. App Cryptex DMG (unencrypted, ~580 MiB — used by Safari settings bundle)
        app_rel = manifest["Cryptex1,AppOS"]["Info"]["Path"]
        app_dst = dest / Path(app_rel).name
        if not app_dst.is_file():
            print(f"  extracting {app_rel} -> {app_dst.name} ...", flush=True)
            with zf.open(app_rel) as src_fp, app_dst.open("wb") as out_fp:
                shutil.copyfileobj(src_fp, out_fp, 8 * 1024 * 1024)
        assert sha256_file(app_dst) == APP_DMG_SHA256, f"AppOS DMG SHA-256 mismatch: {app_dst}"
        print(f"  [OK] {app_dst.name} ({app_dst.stat().st_size / (1024**2):.1f} MiB)")

        # 5. OS & SystemOS DMGs (AEA-encrypted; decrypted using `ipsw` + `/usr/bin/aea`)
        if not args.skip_os_dmg:
            for key in ("OS", "Cryptex1,SystemOS"):
                rel = manifest[key]["Info"]["Path"]
                raw_name = Path(rel).name
                dmg_path = dest / (raw_name[:-4] if raw_name.endswith(".aea") else raw_name)
                if not dmg_path.is_file():
                    aea_dst = dest / raw_name
                    if not aea_dst.is_file():
                        print(f"  extracting {rel} -> {aea_dst.name} ...", flush=True)
                        with zf.open(rel) as src_fp, aea_dst.open("wb") as out_fp:
                            shutil.copyfileobj(src_fp, out_fp, 8 * 1024 * 1024)
                    if raw_name.endswith(".aea"):
                        print(f"  decrypting {aea_dst.name} -> {dmg_path.name} ...", flush=True)
                        dec = uipsw.decrypt_aea(aea_dst)
                        if Path(dec).resolve() != dmg_path.resolve():
                            shutil.move(str(dec), str(dmg_path))
                print(f"  [OK] {dmg_path.name} ({dmg_path.stat().st_size / (1024**3):.2f} GiB)")


def stage_awdl(args: argparse.Namespace) -> None:
    run([
        sys.executable, "-B", str(ROOT / "tools/build_ath12k_awdl_portable.py"),
        "--arch", "arm64e", "--ios-version", "27.0",
    ], dry_run=args.dry_run)


def stage_metal(args: argparse.Namespace) -> None:
    cmd = [
        sys.executable, "-B", str(ROOT / "metal/build_metal_portable.py"),
        "--arch", "arm64e", "--ios-version", "27.0",
    ]
    if args.rust_toolchain:
        cmd += ["--rust-toolchain", args.rust_toolchain]
    run(cmd, dry_run=args.dry_run)


def stage_hal(args: argparse.Namespace) -> None:
    run([
        sys.executable, "-B", str(ROOT / "board/device/scripts/build-opd2404-24A446-hal.py"),
        str(ROOT / "build/hal-24A446"),
    ], dry_run=args.dry_run)


def _compute_vroot_table(dmg: Path, policy_header: Path, out_vroot: Path) -> Path:
    """Stream raw 4 KiB blocks of an attached DMG to build deterministic .vroot hash table
    and verify its SHA-256 against the shipped 544-byte signed manifest.header.bin[88:120]."""
    hdr = policy_header.read_bytes()
    assert len(hdr) == 544, f"Bad policy header: {policy_header}"
    expected_table_sha = hdr[88:120].hex()
    if out_vroot.is_file() and sha256_file(out_vroot) == expected_table_sha:
        print(f"  [OK] Reused verified {out_vroot.name} ({out_vroot.stat().st_size:,} B)", flush=True)
        return out_vroot

    sys.path.insert(0, str(ROOT / "upstream/UniXNU/scripts"))
    from unixnu import userdata as uud

    size = uud.image_size(dmg)
    out_vroot.parent.mkdir(parents=True, exist_ok=True)
    tmp = out_vroot.with_suffix(".vroot.tmp")
    table_h = hashlib.sha256()
    print(f"  hashing 4 KiB blocks of {dmg.name} ({size / (1024**3):.2f} GiB) -> {out_vroot.name} ...", flush=True)
    with tmp.open("wb") as fp, contextlib.closing(uud.disk_blocks(dmg, size)) as blocks:
        for chunk in blocks:
            buf = bytearray()
            mv = memoryview(chunk)
            for off in range(0, len(chunk), 4096):
                buf.extend(hashlib.sha256(mv[off : off + 4096]).digest())
            table_h.update(buf)
            fp.write(buf)
    got = table_h.hexdigest()
    assert got == expected_table_sha, f"{out_vroot.name} hash mismatch: {got} != {expected_table_sha}"
    tmp.replace(out_vroot)
    print(f"  [OK] Verified {out_vroot.name} ({out_vroot.stat().st_size:,} B, sha256={got[:16]})", flush=True)
    return out_vroot


def stage_userdata(args: argparse.Namespace) -> None:
    """Build verified SHNGROOT v2 userdata-root-24A446.simg (with OS.vroot + SystemOS.vroot)
    and optionally resize into dual-boot unixnu-root-24A446.simg when --unixnu-size is given."""
    rel_dir = ROOT / "build/release-24A446"
    vroot_dir = ROOT / "build/vroot-24A446"
    pol_dir = ROOT / "board/device/scripts/policies" / OS_PROFILE
    os_vroot = vroot_dir / "OS.vroot"
    sys_vroot = vroot_dir / "SystemOS.vroot"

    if not args.dry_run:
        if not args.ipsw.is_file():
            raise SystemExit(f"Missing Apple IPSW: {args.ipsw}")
        os_dmg = args.ipsw_cache.resolve() / OS_DMG_NAME
        sys_dmg = args.ipsw_cache.resolve() / SYS_DMG_NAME
        if not os_dmg.is_file() or not sys_dmg.is_file():
            raise SystemExit(f"Missing decrypted OS/SystemOS DMGs in {args.ipsw_cache}. Run `--stage ipsw` first.")
        _compute_vroot_table(os_dmg, pol_dir / "OS/manifest.header.bin", os_vroot)
        _compute_vroot_table(sys_dmg, pol_dir / "SystemOS/manifest.header.bin", sys_vroot)

    unixnu_cli = ROOT / "upstream/UniXNU/unixnu"
    out_dir = ROOT / "build/unixnu-out"
    run([
        sys.executable, str(unixnu_cli), "build", "userdata",
        "-D", str(ROOT / "board/device"),
        "--os", OS_PROFILE,
        "--ipsw", str(args.ipsw),
        "--out", str(out_dir),
        "--object", f"OS.vroot={os_vroot}",
        "--object", f"SystemOS.vroot={sys_vroot}",
    ], cwd=ROOT / "upstream/UniXNU", dry_run=args.dry_run)

    raw_img = out_dir / "caihong" / OS_PROFILE / "opd2404_ipados/userdata/userdata-root.img"
    raw_json = out_dir / "caihong" / OS_PROFILE / "opd2404_ipados/userdata/userdata-root.json"
    simg_out = rel_dir / "userdata-root-24A446.simg"
    if not args.dry_run:
        rel_dir.mkdir(parents=True, exist_ok=True)
    run([
        sys.executable, "-B", str(ROOT / "upstream/UniXNU/scripts/make-android-sparse.py"),
        str(raw_img), str(simg_out),
    ], dry_run=args.dry_run)
    if args.unixnu_size:
        run([
            sys.executable, "-B", str(ROOT / "tools/make_unixnu_simg.py"),
            "--input", str(simg_out),
            "--meta", str(raw_json),
            "--size", str(args.unixnu_size),
            "--out", str(rel_dir / "unixnu-root-24A446.simg"),
        ], dry_run=args.dry_run)


def _ensure_tiano_compress(dry_run: bool) -> None:
    target = ROOT / "build/tools/TianoCompress"
    if target.is_file() or shutil.which("TianoCompress"):
        return
    if dry_run:
        print(f">>> [tools] Would build TianoCompress -> {target}")
        return
    feeds = sorted((ROOT / "build/unixnu-out/feeds").glob("mu_basecore-*/BaseTools/Source/C"))
    if feeds:
        c_dir = feeds[0]
    else:
        edk_dir = ROOT / "build/tools/mu_basecore-src"
        if not (edk_dir / "BaseTools/Source/C/TianoCompress").is_dir():
            edk_dir.parent.mkdir(parents=True, exist_ok=True)
            run(["git", "init", "-q", str(edk_dir)])
            run(["git", "-C", str(edk_dir), "remote", "add", "origin", "https://github.com/microsoft/mu_basecore.git"])
            run(["git", "-C", str(edk_dir), "config", "core.sparseCheckout", "true"])
            (edk_dir / ".git/info/sparse-checkout").write_text("BaseTools/Source/C/\n")
            run(["git", "-C", str(edk_dir), "fetch", "-q", "--depth", "1", "--filter=blob:none", "origin", "cfb93724a06ff86ff5ba971413368a7809ee42a5"])
            run(["git", "-C", str(edk_dir), "checkout", "-q", "FETCH_HEAD"])
        c_dir = edk_dir / "BaseTools/Source/C"
    run(["make", "-C", str(c_dir / "Common")], cwd=c_dir)
    run(["make", "-C", str(c_dir / "TianoCompress")], cwd=c_dir)
    built = c_dir / "bin/TianoCompress"
    if built.is_file():
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(built, target)
        target.chmod(0o755)
        print(f"  [OK] Staged {target}")


def stage_xnu_base(args: argparse.Namespace) -> None:
    if not args.dry_run:
        if not args.ipsw.is_file():
            raise SystemExit(f"Missing Apple IPSW: {args.ipsw}")
        awdl_a = ROOT / "build/ath12k-awdl-arm64e-ios27.0/nw_mainline_awdl.a"
        if not awdl_a.is_file():
            raise SystemExit(f"Missing {awdl_a}. Run `--stage awdl` before `--stage xnu-base`.")
    unixnu_cli = ROOT / "upstream/UniXNU/unixnu"
    out_dir = ROOT / "build/unixnu-out"
    run([
        sys.executable, str(unixnu_cli), "defconfig", DEFCONFIG,
        "-D", str(ROOT / "board/device"),
        "--os", OS_PROFILE,
        "--out", str(out_dir),
    ], cwd=ROOT / "upstream/UniXNU", dry_run=args.dry_run)

    seed_args = []
    if args.data_ramdisk:
        seed_args = ["--data-ramdisk", str(args.data_ramdisk.resolve())]
    elif (ROOT / "build/release-24A446/data-24A446.dbr").is_file():
        seed_args = ["--data-ramdisk", str(ROOT / "build/release-24A446/data-24A446.dbr")]
    else:
        seed_args = ["--init-data"]

    run([
        sys.executable, str(unixnu_cli), "build", "runtime", "kernel",
        "-D", str(ROOT / "board/device"),
        "--os", OS_PROFILE,
        "--ipsw", str(args.ipsw),
        "--out", str(out_dir),
        *seed_args,
    ], cwd=ROOT / "upstream/UniXNU", dry_run=args.dry_run)
    _ensure_tiano_compress(args.dry_run)


def stage_kernel(args: argparse.Namespace) -> None:
    cmd = [
        sys.executable, "-B", str(ROOT / "board/device/scripts/build-opd2404-24A446-kernel.py"),
        "--kernelcache", str(args.ipsw_cache.resolve() / "kernelcache.decompressed"),
        "--out", str(ROOT / "build/release-24A446"),
    ]
    if args.data_ramdisk:
        cmd += ["--data-ramdisk", str(args.data_ramdisk.resolve())]
    run(cmd, dry_run=args.dry_run)


def stage_appsync(args: argparse.Namespace) -> None:
    dmg = args.ipsw_cache.resolve() / OS_DMG_NAME
    if not args.dry_run and not dmg.is_file():
        raise SystemExit(f"Missing decrypted OS DMG: {dmg}. Run `--stage ipsw` first.")
    run([
        sys.executable, "-B", str(ROOT / "board/device/scripts/build-opd2404-24A446-appsync.py"),
        "--dmg", str(dmg),
        "--output", str(ROOT / "build/appsync-24A446"),
    ], dry_run=args.dry_run)


def stage_extras(args: argparse.Namespace) -> None:
    run([
        sys.executable, "-B", str(ROOT / "board/device/scripts/build-opd2404-24A446-extras.py"),
        "--ipsw-cache", str(args.ipsw_cache.resolve()),
        "--out", str(ROOT / "build/extras-24A446"),
    ], dry_run=args.dry_run)


def stage_pack(args: argparse.Namespace) -> None:
    _ensure_tiano_compress(args.dry_run)
    cmd = [
        sys.executable, "-B", str(ROOT / "board/device/scripts/pack-opd2404-24A446.py"),
        "--ipsw-cache", str(args.ipsw_cache.resolve()),
        "--memory-profile", args.memory_profile,
        "--data-reset", str(args.data_reset),
    ]
    run(cmd, dry_run=args.dry_run)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument(
        "--stage",
        choices=("check", "ipsw", "awdl", "metal", "hal", "userdata", "xnu-base", "kernel", "appsync", "extras", "pack", "all"),
        default="check",
        help="Pipeline stage to execute (default: check)",
    )
    ap.add_argument("--ipsw", type=Path, default=IPSW_DEFAULT, help="Path to official 24A446 IPSW")
    ap.add_argument("--ipsw-cache", type=Path, default=ROOT / "build/ipsw/24A446", help="Directory for extracted 24A446 IPSW artifacts")
    ap.add_argument("--skip-os-dmg", action="store_true", help="Skip 8+ GiB OS/SystemOS DMG extraction in `--stage ipsw`")
    ap.add_argument("--unixnu-size", default="", help="Optional exact dual-boot `unixnu` partition size in bytes (decimal or 0x hex) to emit unixnu-root-24A446.simg")
    ap.add_argument("--data-ramdisk", type=Path, default=None, help="Reuse an existing preserved Data seed (.dbr); omit on first install to pass --init-data")
    ap.add_argument("--memory-profile", choices=("auto", "4.75g", "12.95g", "all"), default="auto", help="RAM profile(s) to pack in `--stage pack`")
    ap.add_argument("--data-reset", type=int, choices=(0, 1, 2), default=0, help="Append data-reset=1|2 to default boot entry for first install")
    ap.add_argument("--rust-toolchain", default="", help="Optional Rust toolchain name for NativeMetal (e.g. nightly)")
    ap.add_argument("--strict-hash", action="store_true", help="Enforce exact ColorOS 14.1 firmware SHA-256 match")
    ap.add_argument("--dry-run", action="store_true", help="Print commands without executing them")
    args = ap.parse_args()

    dispatch = {
        "check": [stage_check],
        "ipsw": [stage_ipsw],
        "awdl": [stage_awdl],
        "metal": [stage_metal],
        "hal": [stage_hal],
        "userdata": [stage_userdata],
        "xnu-base": [stage_xnu_base],
        "kernel": [stage_kernel],
        "appsync": [stage_appsync],
        "extras": [stage_extras],
        "pack": [stage_pack],
        "all": [
            stage_check, stage_ipsw, stage_awdl, stage_metal, stage_hal,
            stage_userdata, stage_xnu_base, stage_kernel, stage_appsync, stage_extras, stage_pack,
        ],
    }
    for fn in dispatch[args.stage]:
        fn(args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
