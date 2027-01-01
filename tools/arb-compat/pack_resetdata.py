# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Rights-Reserved: TDM reserved under EU 2019/790 Art. 4(3), subject to LICENSE
"""Variant of pack_vroot_full.py that adds data-reset=1 to the boot args.
Produces payload-resetdata.img + ufswake-ramdisk-reset.bin. Boot it once to
discard a damaged Data overlay (SHNGDATA) and start the Data window over.

Environment:
  CAIHONG_FW    directory with author-ramdisk-fat.img, ufswake.efi,
                kernel.macho.vroot.full (default: script dir)
  CAIHONG_REPO  UniXNU repo root (needs upstream/UniXNU/scripts/unixnu)
  PATH must contain TianoCompress (ramdisk.encode).
"""
import argparse
import hashlib
import os
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
FW = Path(os.environ.get("CAIHONG_FW", HERE))
REPO = Path(os.environ.get("CAIHONG_REPO", HERE.parents[1]))
STAGE = FW / "vroot-stage"
SRC_FAT = FW / "author-ramdisk-fat.img"
OUT_FAT = FW / "payload-resetdata.img"
OUT_RD = FW / "ufswake-ramdisk-reset.bin"
FAT_MIB = 224
DRIVER_TOML = '[[driver]]\npath = "fv:c41b0f6e-7d2a-4c5b-9f31-8a6e2d4c1b77"\nconnect = false\n'

sys.path.insert(0, str(HERE))
import fatbuild  # noqa: E402
try:
    from pyfatfs.PyFatFS import PyFatFS  # noqa: E402
except ImportError:
    PyFatFS = None
sys.path.insert(0, str(REPO / "upstream" / "UniXNU" / "scripts"))
from unixnu import ramdisk  # noqa: E402


def _extract_fat(src_fat: Path, outdir: Path) -> None:
    if PyFatFS is not None:
        fs = PyFatFS(str(src_fat), read_only=True)
        try:
            def _walk(path, dst):
                dst.mkdir(parents=True, exist_ok=True)
                for name in fs.listdir(path):
                    p = path.rstrip("/") + "/" + name
                    if fs.isdir(p):
                        _walk(p, dst / name)
                    else:
                        (dst / name).write_bytes(fs.readbytes(p))
            _walk("/", outdir)
        finally:
            fs.close()
        return
    if shutil.which("mcopy"):
        outdir.mkdir(parents=True, exist_ok=True)
        subprocess.run(["mcopy", "-s", "-i", str(src_fat), "::*", str(outdir)], check=True)
        return
    raise SystemExit("Need either `pyfatfs` or `mtools` (`mcopy`) to extract payload FAT")


def _read_fat_file(fat_img: Path, rel: str) -> bytes:
    if PyFatFS is not None:
        fs = PyFatFS(str(fat_img), read_only=True)
        try:
            return fs.readbytes(rel)
        finally:
            fs.close()
    if shutil.which("mtype"):
        return subprocess.check_output(["mtype", "-i", str(fat_img), "::" + rel])
    raise SystemExit("Need either `pyfatfs` or `mtools` (`mtype`) to verify payload FAT")


def main():
    ap = argparse.ArgumentParser(description="Pack one-shot data-reset=1 ARB-compat payload FAT + UNXNFAT1 ramdisk")
    ap.add_argument("--keep-vroot", action="store_true",
                    help="Keep existing kernel.macho.vroot from payload FAT (for v2 manifest userdata; uses 176 MiB)")
    a = ap.parse_args()

    if STAGE.exists():
        shutil.rmtree(STAGE)
    _extract_fat(SRC_FAT, STAGE)

    ufswake_src = FW / "ufswake.efi"
    if not ufswake_src.is_file():
        ufswake_src = HERE / "ufswake.efi"
    shutil.copyfile(ufswake_src, STAGE / "EFI/UniXNU/Payloads/ufswake.efi")

    fat_mib = FAT_MIB
    vroot_full = FW / "kernel.macho.vroot.full"
    if not a.keep_vroot:
        if not vroot_full.is_file():
            raise SystemExit(f"Missing {vroot_full} (run build_vroot_full.py first, or pass --keep-vroot)")
        shutil.copyfile(vroot_full, STAGE / "EFI/UniXNU/Payloads/kernel.macho.vroot")
    else:
        staged_bytes = sum(p.stat().st_size for p in STAGE.rglob("*") if p.is_file())
        fat_mib = max(176, ((staged_bytes + 16 * 1024 * 1024) // (1024 * 1024) + 7) & ~7)

    toml_path = STAGE / "EFI/UniXNU/unixnu.toml"
    toml = toml_path.read_text(encoding="ascii")
    toml = toml.replace("timeout = 3\n", "timeout = 5\n", 1)
    if "native-ufs-diagnostics=1" not in toml:
        toml = toml.replace('args = "debug=0x14e', 'args = "native-ufs-diagnostics=1 debug=0x14e', 1)
    if 'args = "data-reset=1 ' not in toml:
        toml = toml.replace('args = "native-ufs-diagnostics=1 debug=0x14e', 'args = "data-reset=1 native-ufs-diagnostics=1 debug=0x14e', 1)
    assert 'args = "data-reset=1 ' in toml, "Failed to inject data-reset=1 into default entry args"
    if DRIVER_TOML.strip() not in toml:
        marker = "[[entry]]"
        toml = toml.replace(marker, DRIVER_TOML + marker, 1)
    toml_path.write_text(toml, encoding="ascii", newline="\n")

    fatbuild.build_fat(STAGE, OUT_FAT, "CAIHONGESP", fat_mib)

    total = 0
    for f in sorted(STAGE.rglob("*")):
        if f.is_file():
            rel = "/" + f.relative_to(STAGE).as_posix()
            got = _read_fat_file(OUT_FAT, rel)
            exp = f.read_bytes()
            assert hashlib.sha256(got).hexdigest() == hashlib.sha256(exp).hexdigest(), rel
            total += len(exp)
    print("verified", total, "bytes; stage files across", fat_mib, "MiB volume")

    ramdisk.encode(OUT_FAT, OUT_RD, REPO / "build/tools/edk2", REPO / "board/uefi", REPO)
    print("ramdisk", OUT_RD.name, OUT_RD.stat().st_size, hashlib.sha256(OUT_RD.read_bytes()).hexdigest()[:16])


if __name__ == "__main__":
    main()
