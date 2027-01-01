#!/usr/bin/env python3
"""Unified clean-build orchestrator for OPD2404 (OnePlus Pad Pro / SM8650) iPadOS 18.6.2 (22G100).

Host-only build script; NEVER flashes or writes to any connected device.

Clean-clone build order after preparing firmware/ and ipsw/:
  1. python3 scripts/build-opd2404-22G100.py --stage check
  2. python3 scripts/build-opd2404-22G100.py --stage ipsw
  3. python3 scripts/build-opd2404-22G100.py --stage awdl
  4. python3 scripts/build-opd2404-22G100.py --stage metal
  5. python3 scripts/build-opd2404-22G100.py --stage hal
  6. python3 scripts/build-opd2404-22G100.py --stage userdata
  7. python3 scripts/build-opd2404-22G100.py --stage xnu-base
  8. python3 scripts/build-opd2404-22G100.py --stage appsync
  9. python3 scripts/build-opd2404-22G100.py --stage baseline
 10. python3 scripts/build-opd2404-22G100.py --stage rebuild --build 041 --rtc-anchor COUNTER,UTC
"""
import argparse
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
IPSW_DEFAULT = ROOT / "ipsw" / "iPad_Pro_M4_18.6.2_22G100_Restore.ipsw"
OS_PROFILE = "ipados-18.6.2-22G100"
DEFCONFIG = "opd2404_ipados18_defconfig"
KERNELCACHE_SHA256 = "d17ee95c8785810f0cb1515f194d5480ce9d9d3f73ec4597fecdc66500b988c6"
DEVICETREE_RAW_SHA256 = "7896bcc6e0c7a09f9f1be36fe4881d59ffc93acc3383b9f00d3c4798ecf06f90"


def sha256_file(path: Path) -> str:
    with path.open("rb") as fp:
        return hashlib.file_digest(fp, "sha256").hexdigest()


def run(cmd: list[str], *, cwd: Path = ROOT, env: dict | None = None, dry_run: bool = False) -> None:
    printable = " ".join(str(c) for c in cmd)
    rel = "." if cwd == ROOT else str(cwd.relative_to(ROOT))
    print(f">>> [{rel}] {printable}", flush=True)
    if dry_run:
        return
    merged_env = os.environ.copy()
    if env:
        merged_env.update(env)
    subprocess.run([str(c) for c in cmd], cwd=str(cwd), env=merged_env, check=True)


def find_fw(*candidates: str) -> Path:
    for rel in candidates:
        p = ROOT / rel
        if p.exists():
            return p
    raise SystemExit(f"Missing required firmware input (checked: {', '.join(candidates)})")


def stage_check(args: argparse.Namespace) -> None:
    run(["bash", str(ROOT / "env-check.sh")], dry_run=args.dry_run)
    cmd = [sys.executable, "-B", str(ROOT / "scripts/check-device-prep.py"), "--ipsw", str(args.ipsw)]
    if args.strict_hash:
        cmd.append("--strict-hash")
    run(cmd, dry_run=args.dry_run)


def stage_ipsw(args: argparse.Namespace) -> None:
    """Extract & verify kernelcache.decompressed, DeviceTree.j720ap.raw, trustcaches, and OS DMG."""
    dest = args.ipsw_cache.resolve()
    print(f">>> [ipsw] Extracting 22G100 artifacts from {args.ipsw} -> {dest}", flush=True)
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
            if b.get("Info", {}).get("DeviceClass", "").lower() == "j720ap"
        )
        manifest = ident["Manifest"]

        # 1. DeviceTree.j720ap.im4p -> DeviceTree.j720ap.raw
        dt_rel = manifest["DeviceTree"]["Info"]["Path"]
        dt_raw = dest / "DeviceTree.j720ap.raw"
        if not dt_raw.is_file() or sha256_file(dt_raw) != DEVICETREE_RAW_SHA256:
            im4p_bytes = zf.read(dt_rel)
            (dest / "DeviceTree.j720ap.im4p").write_bytes(im4p_bytes)
            dt_raw.write_bytes(uipsw.im4p_payload(im4p_bytes))
            assert sha256_file(dt_raw) == DEVICETREE_RAW_SHA256, "DeviceTree.j720ap.raw SHA-256 mismatch"
        print(f"  [OK] {dt_raw.name} ({dt_raw.stat().st_size:,} B)")

        # 2. KernelCache -> kernelcache.decompressed (arm64e Mach-O)
        kc_rel = manifest["KernelCache"]["Info"]["Path"]
        kc_out = dest / "kernelcache.decompressed"
        if not kc_out.is_file() or sha256_file(kc_out) != KERNELCACHE_SHA256:
            with tempfile.TemporaryDirectory(prefix="kc-22g100-") as tmp:
                tp = Path(tmp)
                lzfse = tp / "kc.lzfse"
                fat = tp / "kc.fat"
                lzfse.write_bytes(uipsw.im4p_payload(zf.read(kc_rel)))
                subprocess.run(["/usr/bin/compression_tool", "-decode", "-a", "lzfse", "-i", str(lzfse), "-o", str(fat)], check=True)
                magic = fat.read_bytes()[:4]
                if magic in (b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca"):
                    subprocess.run(["xcrun", "lipo", str(fat), "-thin", "arm64e", "-output", str(kc_out)], check=True)
                else:
                    shutil.copyfile(fat, kc_out)
            assert sha256_file(kc_out) == KERNELCACHE_SHA256, "kernelcache.decompressed SHA-256 mismatch"
        print(f"  [OK] {kc_out.name} ({kc_out.stat().st_size:,} B)")

        # 3. TrustCaches
        for key in ("StaticTrustCache", "Cryptex1,SystemTrustCache", "Cryptex1,AppTrustCache"):
            if key not in manifest:
                continue
            tc_rel = manifest[key]["Info"]["Path"]
            tc_dst = dest / Path(tc_rel).name
            if not tc_dst.is_file():
                tc_dst.write_bytes(zf.read(tc_rel))
            print(f"  [OK] {tc_dst.name} ({tc_dst.stat().st_size:,} B)")

        # 4. OS DMG (043-18695-102.dmg) for AppSync & Bluetooth extraction
        os_rel = manifest["OS"]["Info"]["Path"]
        os_name = Path(os_rel).name
        os_dmg = dest / (os_name[:-4] if os_name.endswith(".aea") else os_name)
        if not args.skip_os_dmg and not os_dmg.is_file():
            aea_dst = dest / os_name
            if not aea_dst.is_file():
                print(f"  extracting {os_rel} -> {aea_dst.name} ...", flush=True)
                with zf.open(os_rel) as src_fp, aea_dst.open("wb") as out_fp:
                    shutil.copyfileobj(src_fp, out_fp, 8 * 1024 * 1024)
            if os_name.endswith(".aea"):
                print(f"  decrypting {aea_dst.name} -> {os_dmg.name} ...", flush=True)
                dec = uipsw.decrypt_aea(aea_dst)
                if Path(dec).resolve() != os_dmg.resolve():
                    shutil.move(str(dec), str(os_dmg))
        if os_dmg.is_file():
            print(f"  [OK] {os_dmg.name} ({os_dmg.stat().st_size / (1024**3):.2f} GiB)")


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


def stage_userdata(args: argparse.Namespace) -> None:
    if not args.dry_run and not args.ipsw.is_file():
        raise SystemExit(f"Missing Apple IPSW: {args.ipsw}")
    unixnu_cli = ROOT / "upstream/UniXNU/unixnu"
    out_dir = ROOT / "build/unixnu-out"
    run([
        sys.executable, str(unixnu_cli), "build", "userdata",
        "-D", str(ROOT / "board/device"),
        "--os", OS_PROFILE,
        "--ipsw", str(args.ipsw),
        "--out", str(out_dir),
    ], cwd=ROOT / "upstream/UniXNU", dry_run=args.dry_run)


def _ensure_tiano_compress(dry_run: bool) -> None:
    target = ROOT / "build/tools/TianoCompress"
    if target.is_file() or shutil.which("TianoCompress"):
        return
    if dry_run:
        print(f">>> [tools] Would build TianoCompress -> {target}")
        return
    # Locate edk2 / mu_basecore BaseTools/Source/C from unixnu feeds, or sparse-fetch pinned commit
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
        awdl_a = ROOT / "build/ath12k-awdl-arm64e-ios18.6.2/nw_mainline_awdl.a"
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
    elif (ROOT / "build/release-22G100/data-22G100.dbr").is_file():
        seed_args = ["--data-ramdisk", str(ROOT / "build/release-22G100/data-22G100.dbr")]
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


def stage_appsync(args: argparse.Namespace) -> None:
    dmg = args.ipsw_cache.resolve() / "043-18695-102.dmg"
    if not args.dry_run and not dmg.is_file():
        raise SystemExit(f"Missing decrypted OS DMG: {dmg}. Run `--stage ipsw` first.")
    run([
        sys.executable, "-B", str(ROOT / "board/device/scripts/build-opd2404-appsync-22G100.py"),
        "--dmg", str(dmg),
        "--output", str(ROOT / "build/appsync-22G100"),
    ], dry_run=args.dry_run)


def stage_baseline(args: argparse.Namespace) -> None:
    """Assemble clean build/release-22G100/ baseline from unixnu-out + metal + hal + firmware."""
    rel_dir = ROOT / "build/release-22G100"
    u_base = ROOT / "build/unixnu-out/caihong" / OS_PROFILE / "opd2404_ipados18"
    print(f">>> [baseline] Staging {rel_dir} from {u_base}", flush=True)
    if args.dry_run:
        run([
            sys.executable, "-B", str(ROOT / "board/device/scripts/pack-opd2404-22G100.py"),
            "--skip-simg-hash", "--data-first",
        ], dry_run=True)
        return

    rel_dir.mkdir(parents=True, exist_ok=True)

    # 2. Copy kernel, userdata headers, runtime outputs into build/release-22G100/
    # Derive root.header / system.json / trustcache.bundle / gpuaddon.bin aliases when
    # upstream unixnu emits userdata-root.img/.json and owner-trust.bundle (credit: dhcm001).
    udir = u_base / "userdata"
    root_header = udir / "root.header"
    if not root_header.is_file() and (udir / "userdata-root.img").is_file():
        with (udir / "userdata-root.img").open("rb") as fh:
            hdr = fh.read(4096)
        if hdr[:8] != b"SHNGROOT":
            raise SystemExit(f"userdata-root.img has no SHNGROOT manifest: {udir}")
        root_header.write_bytes(hdr)
    system_json = udir / "system.json"
    if not system_json.is_file() and (udir / "userdata-root.json").is_file():
        system_json.write_bytes((udir / "userdata-root.json").read_bytes())

    rdir = u_base / "runtime"
    generated = {}
    if (rdir / "generated.json").is_file():
        generated = json.loads((rdir / "generated.json").read_text())
    trust_bundle = rdir / "trustcache.bundle"
    if not trust_bundle.is_file():
        for cand in (rdir / "owner-trust.bundle", Path(generated["trust_cache"]) if generated.get("trust_cache") else None):
            if cand and Path(cand).is_file():
                trust_bundle = Path(cand)
                break
    gpu_addon = rdir / "gpuaddon.bin"
    if not gpu_addon.is_file() and generated.get("gpu_addon") and Path(generated["gpu_addon"]).is_file():
        gpu_addon = Path(generated["gpu_addon"])

    copies = [
        (u_base / "kernel/kernel.macho", rel_dir / "kernel.macho"),
        (u_base / "kernel/kernel.json", rel_dir / "kernel.json"),
        (root_header, rel_dir / "root.header"),
        (system_json, rel_dir / "system-22G100.json"),
        (rdir / "data.dbr", rel_dir / "data-22G100.dbr"),
        (trust_bundle, rel_dir / "trustcache.bundle"),
    ]
    for src, dst in copies:
        if not src.is_file():
            raise SystemExit(f"Missing baseline input: {src} (ensure --stage userdata and --stage xnu-base succeeded)")
        shutil.copy2(src, dst)

    # 3. Stage gpuaddon.bin from scratch (NGPUADD2) with Metal + publish marker + HAL + WCN7850/Adreno/Iris firmware
    metal_bundle = ROOT / "build/metal-arm64e-ios18.6/out/NativeAdrenoMetal.bundle"
    hal_bundle = ROOT / "build/hal-22G100/ShengAudio.driver"
    wcn_dir = find_fw("firmware/wcn7850", "board/firmware/firmware/ath12k/WCN7850/hw2.0")
    adreno_dir = find_fw("firmware/adreno", "board/firmware/adreno")
    vpu_mbn = find_fw("firmware/pad-info/vpu33_4v.mbn", "board/pad-info/vpu33_4v.mbn")
    with tempfile.TemporaryDirectory(prefix="fw-stage-") as td:
        tp = Path(td)
        base_addon = gpu_addon
        if not base_addon.is_file():
            import struct
            base_addon = tp / "empty-addon.bin"
            base_addon.write_bytes(b"NGPUADD2" + struct.pack("<IIQ", 0, 0, 24))
        addons_meta = tp / "addons"
        addons_meta.mkdir(parents=True)
        (addons_meta / "NativeAdrenoMetal.publish").write_bytes(b"1\n")
        qcom_sm = tp / "qcom/sm8650"
        qcom_sm.mkdir(parents=True)
        for f in adreno_dir.iterdir():
            if f.is_file() and f.name != "manifest.json":
                shutil.copy2(f, qcom_sm / f.name)
        shutil.copy2(vpu_mbn, qcom_sm / "vpu33_4v.mbn")
        wcn_clean = tp / "ath12k/WCN7850/hw2.0"
        wcn_clean.mkdir(parents=True)
        for f in wcn_dir.iterdir():
            if f.is_file() and f.name != "manifest.json":
                shutil.copy2(f, wcn_clean / f.name)
        run([
            sys.executable, "-B", str(ROOT / "upstream/UniXNU/scripts/addon-add-dir.py"),
            str(base_addon), str(rel_dir / "gpuaddon.bin"),
            "addons", str(addons_meta),
            "addons/NativeAdrenoMetal.bundle", str(metal_bundle),
            "board-audio/ShengAudio.driver", str(hal_bundle),
            "firmware/ath12k/WCN7850/hw2.0", str(wcn_clean),
            "firmware/qcom/sm8650", str(qcom_sm),
        ])

    _ensure_tiano_compress(False)
    run([
        sys.executable, "-B", str(ROOT / "board/device/scripts/pack-opd2404-22G100.py"),
        "--skip-simg-hash", "--data-first",
    ])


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


def _extract_boot_kernel_segment(boot_img: Path, out_kernel: Path) -> None:
    """Extract the Android boot image kernel segment (v0/v1/v2/v3/v4) for fv_inject.py."""
    import struct
    raw = boot_img.read_bytes()
    if raw[:8] != b"ANDROID!":
        raise SystemExit(f"Invalid Android boot image (missing ANDROID! magic): {boot_img}")
    hv = struct.unpack_from("<I", raw, 40)[0]
    if hv >= 3:
        k_sz, _, _, hdr_sz = struct.unpack_from("<4I", raw, 8)
        page = 4096
        k_off = page * max(1, -(-hdr_sz // page))
    else:
        k_sz, _, _, _, _, _, _, page = struct.unpack_from("<8I", raw, 8)
        k_off = page
    out_kernel.write_bytes(raw[k_off:k_off + k_sz])


def stage_arb_boot(args: argparse.Namespace) -> None:
    """Build universal ARB=0 (unblown) & ARB=1 (1x blown) header_version=2 boot.img with ufswake.efi.

    Integrates downstream dhcm001/UniXNU-caihong (public-22g100-boot) boot-chain logic:
    - Injects ufswake.efi (UIC 0x18 DME_HIBERNATE_EXIT) into SILICIUM_UEFI.fd DXE FV.
    - Adds [[driver]] path="fv:c41b0f6e-7d2a-4c5b-9f31-8a6e2d4c1b77" connect=false to unixnu.toml.
    - Optionally computes full-envelope VerifiedRoot (224 MiB FAT32) for manifest v1 userdata.
    - Packs Android boot header_version=2 with your device's DTB (never flashes or modifies fuses).
    """
    arb_tools = ROOT / "tools/arb-compat"
    out_dir = ROOT / f"build/arb-boot-{args.build}"

    if args.arb_source:
        src_dir = args.arb_source.resolve()
    else:
        candidates = sorted(ROOT.glob(f"build/rebuild-{args.build}-*"), key=lambda p: p.stat().st_mtime, reverse=True)
        src_dir = candidates[0] if candidates else (ROOT / "build/release-22G100")

    if args.dtb:
        dtb_path = args.dtb.resolve()
    elif args.dry_run:
        dtb_path = ROOT / "firmware/pad-info/live.dtb"
    else:
        dtb_path = find_fw(
            "firmware/pad-info/live.dtb", "firmware/uefi/caihong.dtb", "board/firmware/caihong.dtb"
        )
    print(f">>> [arb-boot] Source: {src_dir} | DTB: {dtb_path} | Out: {out_dir}", flush=True)

    env = {
        "CAIHONG_FW": str(out_dir),
        "CAIHONG_REPO": str(ROOT),
    }
    if args.simg:
        env["CAIHONG_SIMG"] = str(args.simg.resolve())
    else:
        default_simg = ROOT / "build/unixnu-out/caihong" / OS_PROFILE / "opd2404_ipados18/userdata/userdata-root.simg"
        if default_simg.is_file():
            env["CAIHONG_SIMG"] = str(default_simg)

    if args.dry_run:
        run([sys.executable, "-B", str(arb_tools / "fv_inject.py")], env=env, dry_run=True)
        if args.full_vroot:
            run([sys.executable, "-B", str(arb_tools / "build_vroot_full.py")], env=env, dry_run=True)
        pack_flags = [] if args.full_vroot else ["--keep-vroot"]
        run([sys.executable, "-B", str(arb_tools / "pack_vroot_full.py"), *pack_flags], env=env, dry_run=True)
        run([sys.executable, "-B", str(arb_tools / "make_boot.py"), "--dtb", str(dtb_path)], env=env, dry_run=True)
        if args.with_reset:
            run([sys.executable, "-B", str(arb_tools / "pack_resetdata.py"), *pack_flags], env=env, dry_run=True)
            run([sys.executable, "-B", str(arb_tools / "make_boot.py"), "--reset", "--dtb", str(dtb_path)], env=env, dry_run=True)
        return

    src_boot = src_dir / "boot.img"
    src_payload = src_dir / "payload.img"
    if not src_boot.is_file() or not src_payload.is_file():
        raise SystemExit(
            f"Missing boot.img or payload.img in {src_dir}.\n"
            f"Run `--stage baseline` or `--stage rebuild --build {args.build}` first, or pass --arb-source <dir>."
        )
    if not dtb_path.is_file():
        raise SystemExit(f"Missing device DTB: {dtb_path} (pass --dtb /path/to/your-live.dtb)")

    out_dir.mkdir(parents=True, exist_ok=True)
    _extract_boot_kernel_segment(src_boot, out_dir / "author-kernel.bin")
    shutil.copy2(src_payload, out_dir / "author-ramdisk-fat.img")
    shutil.copy2(arb_tools / "ufswake.efi", out_dir / "ufswake.efi")
    shutil.copy2(dtb_path, out_dir / "live-recovery-fdt.dtb")

    _ensure_tiano_compress(False)
    run([sys.executable, "-B", str(arb_tools / "fv_inject.py")], env=env)
    if args.full_vroot:
        if "CAIHONG_SIMG" not in env or not Path(env["CAIHONG_SIMG"]).is_file():
            raise SystemExit("--full-vroot requires `--simg /path/to/userdata-root*.simg` (or built userdata-root.simg)")
        run([sys.executable, "-B", str(arb_tools / "build_vroot_full.py")], env=env)
    pack_flags = [] if args.full_vroot else ["--keep-vroot"]
    run([sys.executable, "-B", str(arb_tools / "pack_vroot_full.py"), *pack_flags], env=env)
    run([sys.executable, "-B", str(arb_tools / "make_boot.py"), "--dtb", "live-recovery-fdt.dtb"], env=env)
    if args.with_reset:
        run([sys.executable, "-B", str(arb_tools / "pack_resetdata.py"), *pack_flags], env=env)
        run([sys.executable, "-B", str(arb_tools / "make_boot.py"), "--reset", "--dtb", "live-recovery-fdt.dtb"], env=env)
    print(f">>> [arb-boot] Ready: {out_dir / 'boot-ufswake-vroot-v2.img'} (safe for fastboot boot on ARB=0 and ARB=1)", flush=True)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument(
        "--stage",
        choices=("check", "ipsw", "awdl", "metal", "hal", "userdata", "xnu-base", "appsync", "baseline", "rebuild", "arb-boot", "all"),
        default="check",
        help="Pipeline stage to execute (default: check)",
    )
    ap.add_argument("--ipsw", type=Path, default=IPSW_DEFAULT, help="Path to iPad_Pro_M4_18.6.2_22G100_Restore.ipsw")
    ap.add_argument("--ipsw-cache", type=Path, default=ROOT / "build/ipsw/22G100", help="Target directory for extracted 22G100 IPSW artifacts")
    ap.add_argument("--skip-os-dmg", action="store_true", help="Skip 8 GiB OS DMG extraction in `--stage ipsw` (for quick kernelcache/DTB check)")
    ap.add_argument("--build", default="041", help="Target rebuild profile for `--stage rebuild/arb-boot/all` (default: 041)")
    ap.add_argument("--rtc-anchor", default="", help="Measured COUNTER,UTC pair from your tablet for builds 010..041")
    ap.add_argument("--baseline-dir", type=Path, default=None, help="Override baseline release directory")
    ap.add_argument("--arb-source", type=Path, default=None, help="Source dir containing boot.img + payload.img for `--stage arb-boot`")
    ap.add_argument("--dtb", type=Path, default=None, help="Device DTB for `--stage arb-boot` (default: firmware/pad-info/live.dtb)")
    ap.add_argument("--simg", type=Path, default=None, help="Sparse userdata image for `--stage arb-boot --full-vroot`")
    ap.add_argument("--full-vroot", action="store_true", help="Compute full-envelope vroot (224 MiB FAT32) for manifest v1 userdata")
    ap.add_argument("--with-reset", action="store_true", help="Also emit one-shot data-reset=1 recovery boot image in `--stage arb-boot`")
    ap.add_argument("--data-ramdisk", type=Path, default=None, help="Reuse an existing preserved Data seed (.dbr); omit on first install to pass --init-data")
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
        "appsync": [stage_appsync],
        "baseline": [stage_baseline],
        "rebuild": [stage_rebuild],
        "arb-boot": [stage_arb_boot],
        "all": [
            stage_check, stage_ipsw, stage_awdl, stage_metal, stage_hal,
            stage_userdata, stage_xnu_base, stage_appsync, stage_baseline, stage_rebuild,
        ],
    }
    for fn in dispatch[args.stage]:
        fn(args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
