#!/usr/bin/env python3
"""Build the complete R5 24A446 kernel.macho from a clean-clone UniXNU tree.

Takes the freshly built base XNU tree produced by `--stage xnu-base`:
  1. Compiles all 10 materialized R5 XNU 12377.121.6 overrides from drivers/opd2404-src/:
       arm_vm_init.c, pmap.c, hvg_sysctl.c, IOUserClient.cpp, vfs_attrlist.c,
       vfs_lookup.c, kpi_vfs.c, kern_exec.c, kern_trustcache.c (+ appsync_trust.inc), ubc_subr.c
  2. Recompiles the 16 zero-overlap XNU objects at -Oz (including kernel_tests.o,
     explicitly excluding vm_tests.o and skmem_test.o) for __TEXT_EXEC headroom.
  3. Relinks mach.development.bcm2837.unstripped.noctf with the R5 objects,
     libNativeLegacyDisplay.late.a, libShengSourceStorage.a, and nw_mainline_awdl.a.
  4. Runs emit_prelink.py (including AppleHIDALSService + FairPlayIOKit w/ +4 interior
     pointer matching) against the user's 24A446 kernelcache.decompressed.
  5. Verifies all R5 markers & Data seed UUID, and stages outputs to build/release-24A446/.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
import shlex
import shutil
import subprocess as sp
import sys
import tempfile
from pathlib import Path

WORKSPACE = Path(__file__).resolve().parents[3]
SRC_R5 = WORKSPACE / "drivers/opd2404-src"
OS_PROFILE = "ipados-27.0.1-24A446"
KERNELCACHE_SHA256 = "38e6d9fa5f789b8228f4617ef4c6d2a3fd8ab564abdc9b62920f1db53fc1780a"

# 10 materialized R5 XNU overrides (exact compile-record paths relative to XNU_OBJ)
XNU_OVERRIDES = [
    ("osfmk/DEVELOPMENT/arm_vm_init.o.json", "osfmk/arm64/arm_vm_init.c", "arm_vm_init.c", ("osfmk", "osfmk/arm64"), frozenset()),
    ("osfmk/DEVELOPMENT/pmap.o.json", "osfmk/arm/pmap/pmap.c", "pmap.c", ("osfmk", "osfmk/arm/pmap"), frozenset()),
    ("bsd/DEVELOPMENT/hvg_sysctl.o.json", "bsd/kern/hvg_sysctl.c", "hvg_sysctl.c", (), frozenset()),
    ("iokit/DEVELOPMENT/IOUserClient.cpo.json", "iokit/Kernel/IOUserClient.cpp", "IOUserClient.cpp", ("iokit/Kernel",), frozenset()),
    ("bsd/DEVELOPMENT/vfs_attrlist.o.json", "bsd/vfs/vfs_attrlist.c", "vfs_attrlist.c", (), frozenset()),
    ("bsd/DEVELOPMENT/vfs_lookup.o.json", "bsd/vfs/vfs_lookup.c", "vfs_lookup.c", ("bsd/vfs",), frozenset()),
    ("bsd/DEVELOPMENT/kpi_vfs.o.json", "bsd/vfs/kpi_vfs.c", "kpi_vfs.c", (), frozenset()),
    ("bsd/DEVELOPMENT/kern_exec.o.json", "bsd/kern/kern_exec.c", "kern_exec.c", ("bsd/kern",),
     frozenset({"_appsync_mount_stages", "_appsync_mount_status", "_cai_ls_boot_stats"})),
    ("bsd/DEVELOPMENT/kern_trustcache.o.json", "bsd/kern/kern_trustcache.c", "kern_trustcache.c", ("bsd/kern",),
     frozenset({"_appsync_trust_user_code", "_appsync_is_user_code"})),
    ("bsd/DEVELOPMENT/ubc_subr.o.json", "bsd/kern/ubc_subr.c", "ubc_subr.c", ("bsd/kern",), frozenset()),
]

# 16 zero-overlap XNU objects recompiled at -Oz (never vm_tests.o or skmem_test.o!)
OZ_XNU_RELS = (
    "osfmk/DEVELOPMENT/vm_parameter_validation_kern.o",
    "bsd/DEVELOPMENT/dtrace.o",
    "iokit/DEVELOPMENT/Tests.cpo",
    "osfmk/DEVELOPMENT/platform_tests.o",
    "bsd/DEVELOPMENT/systrace_args.o",
    "iokit/DEVELOPMENT/IOStatistics.cpo",
    "bsd/DEVELOPMENT/copyio_tests.o",
    "bsd/DEVELOPMENT/fasttrap.o",
    "bsd/DEVELOPMENT/vfs_exclave_fs.o",
    "bsd/DEVELOPMENT/dtrace_glue.o",
    "bsd/DEVELOPMENT/packet_mangler.o",
    "bsd/DEVELOPMENT/fasttrap_isa.o",
    "osfmk/DEVELOPMENT/bitmap_test.o",
    "bsd/DEVELOPMENT/kern_symfile.o",
    "osfmk/DEVELOPMENT/kdp.o",
    "osfmk/DEVELOPMENT/kernel_tests.o",
)


def sha256_file(path: Path) -> str:
    with path.open("rb") as fp:
        return hashlib.file_digest(fp, "sha256").hexdigest()


def gsyms(obj: Path) -> set[str]:
    out = sp.check_output(["nm", "-g", "--defined-only", str(obj)], text=True)
    return {line.split()[-1] for line in out.splitlines() if line.strip()}


def parse_link_cmd(tree: Path, xnu_obj: Path) -> list[str]:
    """Extract the exact ld command line used by the XNU build from kernel.log or link.filelist."""
    log_p = tree.parent / "logs/kernel.log"
    if log_p.is_file():
        for line in reversed(log_p.read_text(errors="replace").splitlines()):
            if "mach.development.bcm2837.unstripped.noctf" in line and ("ld " in line or "/ld " in line) and "-filelist" in line:
                toks = shlex.split(line.strip())
                # Strip any leading make/env wrapper before clang/ld
                for idx, tok in enumerate(toks):
                    if tok.endswith("/ld") or tok == "ld":
                        return toks[idx:]
    raise SystemExit(
        f"Could not find native XNU link command in {log_p}. Run `--stage xnu-base` first."
    )


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument(
        "--tree",
        type=Path,
        default=WORKSPACE / "build/unixnu-out/caihong" / OS_PROFILE / "opd2404_ipados/tree",
    )
    ap.add_argument(
        "--kernelcache",
        type=Path,
        default=WORKSPACE / "build/ipsw/24A446/kernelcache.decompressed",
    )
    ap.add_argument("--data-ramdisk", type=Path, default=None)
    ap.add_argument("--out", type=Path, default=WORKSPACE / "build/release-24A446")
    args = ap.parse_args()

    tree = args.tree.resolve()
    xnu_obj = tree / "build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837"
    xnu_src = tree / ".cache/xnu-work"
    rel_out = args.out.resolve()
    work = WORKSPACE / "build/r5-kernel-work"
    work.mkdir(parents=True, exist_ok=True)
    rel_out.mkdir(parents=True, exist_ok=True)

    kc = args.kernelcache.resolve()
    if not kc.is_file():
        kc = WORKSPACE / "build/unixnu-out/ipsw" / OS_PROFILE / "kernelcache.decompressed"
    assert kc.is_file() and sha256_file(kc) == KERNELCACHE_SHA256, f"Missing or bad 24A446 kernelcache: {kc}"

    # 1. Compile 10 materialized R5 XNU overrides
    print("[1/4] Compiling 10 materialized R5 XNU 12377.121.6 overrides...", flush=True)
    swaps: list[tuple[str, str]] = []
    for rel_json, rel_orig, r5_name, extra_incs, allowed_new in XNU_OVERRIDES:
        rec = json.loads((xnu_obj / rel_json).read_text().strip().rstrip(","))
        orig_src = xnu_src / rel_orig
        staged_src = SRC_R5 / r5_name
        assert staged_src.is_file(), f"Missing R5 XNU source: {staged_src}"
        out_o = work / Path(rec["output"]).name
        cmd = list(rec["arguments"])
        assert cmd.count(str(orig_src)) == 1, f"Source anchor {orig_src} missing in {rel_json}"
        cmd[cmd.index(str(orig_src))] = str(staged_src)
        cmd[cmd.index("-o") + 1] = str(out_o)
        cmd.extend(["-I", str(SRC_R5)])
        for inc in extra_incs:
            cmd.extend(["-I", str(xnu_src / inc)])
        sp.run(cmd, cwd=rec["directory"], check=True)
        orig_o = Path(rec["directory"]) / rec["output"]
        added = gsyms(out_o) - gsyms(orig_o)
        removed = gsyms(orig_o) - gsyms(out_o)
        assert not removed and added == set(allowed_new), (
            f"Symbol diff on {out_o.name}: added={added} removed={removed} expected={set(allowed_new)}"
        )
        swaps.append((str(orig_o), str(out_o)))
        print(f"  [OK] {out_o.name} ({out_o.stat().st_size:,} B)", flush=True)

    # 2. Recompile 16 zero-overlap XNU objects at -Oz
    print(f"[2/4] Recompiling {len(OZ_XNU_RELS)} zero-overlap XNU objects at -Oz...", flush=True)
    oz_dir = work / "xnu-oz"
    oz_dir.mkdir(exist_ok=True)
    link_fl_lines = (xnu_obj / "link.filelist").read_text().splitlines()
    link_fl_set = set(link_fl_lines)

    def compile_oz(rel: str):
        rec_p = xnu_obj / (rel + ".json")
        if not rec_p.is_file():
            return None
        rec = json.loads(rec_p.read_text().strip().rstrip(","))
        orig_o = Path(rec["directory"]) / rec["output"]
        if str(orig_o) not in link_fl_set:
            return None
        out_o = oz_dir / Path(rel).name
        if not out_o.is_file():
            cmd = [("-Oz" if a in ("-Os", "-O2", "-O3") else a) for a in rec["arguments"]]
            if "-Oz" not in cmd:
                cmd.append("-Oz")
            cmd.append("-mno-outline")
            cmd[cmd.index("-o") + 1] = str(out_o)
            sp.run(cmd, cwd=rec["directory"], check=True)
        assert gsyms(out_o) == gsyms(orig_o), f"Symbol diff on -Oz {rel}"
        return str(orig_o), str(out_o)

    with ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 4)) as pool:
        oz_swaps = [x for x in pool.map(compile_oz, OZ_XNU_RELS) if x is not None]
    assert len(oz_swaps) >= 15, f"Expected >=15 -Oz XNU swaps, got {len(oz_swaps)}"
    swaps.extend(oz_swaps)
    print(f"  [OK] {len(oz_swaps)} -Oz objects verified with exact symbol parity", flush=True)

    # 3. Relink native XNU candidate
    print("[3/4] Relinking R5 native XNU candidate...", flush=True)
    ld_cmd = parse_link_cmd(tree, xnu_obj)
    fl_text = "\n".join(link_fl_lines) + "\n"
    for old_o, new_o in swaps:
        assert fl_text.count(old_o + "\n") == 1, f"Expected 1 occurrence of {old_o} in link.filelist"
        fl_text = fl_text.replace(old_o + "\n", new_o + "\n", 1)
    cand_fl = work / "link.filelist"
    cand_fl.write_text(fl_text)
    cand_native = work / "mach.development.bcm2837.unstripped.noctf"

    new_ld = list(ld_cmd)
    new_ld[new_ld.index("-filelist") + 1] = str(cand_fl)
    new_ld[new_ld.index("-o") + 1] = str(cand_native)
    sp.run(new_ld, cwd=str(xnu_obj), check=True)

    cand_bytes = cand_native.read_bytes()
    for marker in (
        b"cai-vmm: hide %s",
        b"OPD2404BATT000001",
        b"[appsync-runtime]",
        b"[appsync-trust]",
        b"appsync=1",
        b"opd2404-iris33=1",
        b"vt-paravirt=1",
        b"SoftwareAES: IOAESAccelerator registered",
        b"IO80211P2PInterface",
        b"XuanyuanAwdlUserClient",
        b"IOGLESMetalBundleName",
    ):
        assert marker in cand_bytes, f"Missing expected R5 marker in native kernel: {marker!r}"

    # Verify Data seed UUID is embedded in native kernel
    seed = args.data_ramdisk or (tree.parent / "runtime/data.dbr")
    if seed.is_file():
        sys.path.insert(0, str(WORKSPACE / "upstream/UniXNU/scripts"))
        from unixnu.runtime import seed_uuid
        sid = seed_uuid(tree, seed)
        assert sid.encode() in cand_bytes, f"Data seed UUID {sid} not embedded in native kernel"
        print(f"  [OK] Data seed UUID {sid} verified in native kernel", flush=True)

    # 4. Prelink against 24A446 kernelcache (with AppleHIDALSService + FairPlayIOKit)
    print("[4/4] Running XnuPrelink emit_prelink.py (AppleHIDALSService + FairPlayIOKit)...", flush=True)
    import tomllib
    board_cfg = tomllib.loads((WORKSPACE / "board/device/board.toml").read_text())
    roots = board_cfg["os_overrides"][OS_PROFILE]["kernel"]["prelink"]["roots"]
    assert "com.apple.driver.AppleHIDALSService" in roots and "com.apple.driver.FairPlayIOKit" in roots

    prelink_out = work / "prelink"
    shutil.rmtree(prelink_out, ignore_errors=True)
    prelink_out.mkdir(parents=True)
    out_macho = prelink_out / "kernel.macho"
    ref_kernel = tree / "build/xnu/fileset-reference/mach.release.bcm2837.unstripped.noctf"
    assert ref_kernel.is_file(), f"Missing fileset reference kernel: {ref_kernel}"

    cmd = [
        sys.executable, "-B", str(tree / "kits/XnuPrelink/emit_prelink.py"),
        "--kernel", str(cand_native),
        "--prelinked", str(kc),
        "--slide=-0x1000000",
        "--early-security-init", "com.apple.driver.AppleMobileFileIntegrity=0xfffffe00092551ac",
        "--fileset-reference", str(ref_kernel),
        "--allow-missing",
        "--output", str(out_macho),
    ]
    for r in roots:
        cmd.extend(["--root", r])
    sp.run(cmd, cwd=str(tree), check=True)

    kjson = json.loads(out_macho.with_suffix(".json").read_text())
    assert kjson.get("loadable") and kjson.get("runtime_qualified"), f"Prelink failed qualification: {kjson.get('missing')}"
    assert "com.apple.driver.FairPlayIOKit" in kjson["closure"]
    assert "com.apple.driver.AppleHIDALSService" in kjson["closure"]

    # Attach adreno_abi_sha256 & copy outputs to build/release-24A446/
    abi_h = tree / "drivers/Adreno740/NativeAdrenoABI.h"
    if abi_h.is_file():
        kjson["adreno_abi_sha256"] = sha256_file(abi_h)
    shutil.copy2(out_macho, rel_out / "kernel.macho")
    shutil.copy2(out_macho.with_suffix(".map.json"), rel_out / "kernel.map.json")
    (rel_out / "kernel.json").write_text(json.dumps(kjson, indent=2, sort_keys=True) + "\n")
    shutil.copy2(tree / "build/sheng-source-storage/root-policies.bin", rel_out / "root-policies.bin")
    shutil.copy2(tree / "build/native-legacy-display/sensor-registry.bin", rel_out / "sensor-registry.bin")
    if seed.is_file():
        shutil.copy2(seed, rel_out / "data-24A446.dbr")
    print(f"PASS R5 kernel staged -> {rel_out / 'kernel.macho'} ({(rel_out / 'kernel.macho').stat().st_size:,} B, sha256={sha256_file(rel_out / 'kernel.macho')[:16]})")


if __name__ == "__main__":
    main()
