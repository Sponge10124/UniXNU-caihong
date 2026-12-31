#!/usr/bin/env python3
"""Build OPD2404 R5 ShengAudio.driver HAL for iPadOS 27.0.1 (24A446, arm64e).

Compiles materialized R5 drivers/audio-hal/ShengAudioPlugIn.c + AID2029 4-ch mic / stereo
speaker Tunings into build/hal-24A446/ShengAudio.driver and ad-hoc signs with 4 KiB pages.
"""
import argparse
import hashlib
import json
import re
import shutil
import subprocess as sp
import tempfile
from pathlib import Path

WORKSPACE = Path(__file__).resolve().parents[3]
HAL_SRC_DIR = WORKSPACE / "drivers/audio-hal"
PACKAGE_DIR = WORKSPACE / "board/device/package"
TARGET = "arm64e-apple-ios27.0"


def sdk(platform: str) -> Path:
    return Path(sp.check_output(["xcrun", "--sdk", platform, "--show-sdk-path"], text=True).strip())


def sha256_file(path: Path) -> str:
    with path.open("rb") as fp:
        return hashlib.file_digest(fp, "sha256").hexdigest()


def inspect(bundle: Path) -> str:
    sp.run(["codesign", "--verify", "--strict", str(bundle)], check=True)
    desc = sp.check_output(["codesign", "-dvvvv", str(bundle)], stderr=sp.STDOUT, text=True)
    assert "Identifier=org.unixnu.sheng.audio\n" in desc, desc
    assert "Page size=4096" in desc, desc
    m = re.search(r"^CDHash=([a-f0-9]{40})$", desc, re.M)
    assert m, desc
    return m.group(1)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("out", nargs="?", type=Path, default=WORKSPACE / "build/hal-24A446")
    args = ap.parse_args()

    out = args.out.resolve()
    bundle = out / "ShengAudio.driver"
    shutil.rmtree(bundle, ignore_errors=True)
    bundle.mkdir(parents=True)

    src = HAL_SRC_DIR / "ShengAudioPlugIn.c"
    assert src.is_file(), f"Missing HAL source: {src}"
    shutil.copy2(HAL_SRC_DIR / "Info.plist", bundle / "Info.plist")
    shutil.copytree(HAL_SRC_DIR / "Tunings", bundle / "Tunings")

    # Verify R5 4-ch mic_general.dspg graph is in place
    dspg = (bundle / "Tunings/VAD/mic_general.dspg").read_bytes()
    assert dspg.count(b"(48000 4)") == 2, "Expected R5 4-channel AID2029 mic_general.dspg"

    with tempfile.TemporaryDirectory(prefix="hal-24a446-") as tmp:
        headers = Path(tmp) / "CoreAudio"
        headers.mkdir()
        mac_audio = sdk("macosx") / "System/Library/Frameworks/CoreAudio.framework/Headers"
        for name in ("AudioServerPlugIn.h", "AudioHardwareBase.h", "AudioHardware.h"):
            (headers / name).symlink_to(mac_audio / name)
        sp.run([
            "xcrun", "clang", "-target", TARGET, "-isysroot", str(sdk("iphoneos")),
            "-I", tmp, "-I", str(PACKAGE_DIR),
            "-O2", "-g0", "-Wall", "-Wextra", "-Werror",
            "-bundle", "-fvisibility=hidden",
            "-framework", "CoreFoundation", "-framework", "IOKit",
            str(src), "-o", str(bundle / "ShengAudio"),
        ], check=True)

    sp.run([
        "codesign", "--force", "--sign", "-", "--pagesize", "4096",
        "--identifier", "org.unixnu.sheng.audio", str(bundle),
    ], check=True)

    cdhash = inspect(bundle)
    summary = {
        "cdhash": cdhash,
        "target": TARGET,
        "source_sha256": sha256_file(src),
        "binary_sha256": sha256_file(bundle / "ShengAudio"),
        "logical_channels": 4,
        "physical_channels": 2,
        "speaker_channels": 2,
        "acoustic_id": 2029,
    }
    (out / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")
    print(f"PASS HAL {bundle} ({TARGET}) CDHash={cdhash}")


if __name__ == "__main__":
    main()
