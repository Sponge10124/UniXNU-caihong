#!/usr/bin/env python3
"""Build OPD2404 R5 AppSync + SpringBoard UI adapter (Viewport.m + Spotlight.m) from user's 24A446 OS DMG."""
import argparse
import contextlib
import plistlib
import subprocess as sp
import sys
import tempfile
from pathlib import Path

WORKSPACE = Path(__file__).resolve().parents[3]
APPSYNC_BUILD = WORKSPACE / "drivers/appsync-src/build.py"


@contextlib.contextmanager
def mount_readonly(dmg: Path, work: Path):
    info = plistlib.loads(sp.check_output(["hdiutil", "info", "-plist"]))
    for entry in info.get("images", []):
        if Path(entry.get("image-path", "")).resolve() != dmg.resolve():
            continue
        if entry.get("writeable", True):
            raise SystemExit(f"{dmg} is already attached writable; detach it first")
        mounts = [
            Path(item["mount-point"])
            for item in entry.get("system-entities", [])
            if item.get("mount-point") and (Path(item["mount-point"]) / "sbin/launchd").is_file()
        ]
        if len(mounts) == 1:
            yield mounts[0]
            return
    mp = work / "os-mount"
    mp.mkdir(parents=True)
    attached = plistlib.loads(
        sp.check_output([
            "hdiutil", "attach", "-readonly", "-nobrowse",
            "-mountpoint", str(mp), "-plist", str(dmg),
        ])
    )
    dev = attached["system-entities"][0]["dev-entry"]
    try:
        yield mp
    finally:
        sp.run(["hdiutil", "detach", dev], check=True)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--dmg", type=Path, default=WORKSPACE / "build/ipsw/24A446/043-68950-668.dmg")
    ap.add_argument("--output", type=Path, default=WORKSPACE / "build/appsync-24A446")
    args = ap.parse_args()

    dmg = args.dmg.resolve()
    out = args.output.resolve()
    if not dmg.is_file():
        raise SystemExit(f"Missing decrypted 24A446 OS DMG: {dmg}. Run `--stage ipsw` first.")
    with tempfile.TemporaryDirectory(prefix="opd-appsync-24a446-") as tmp:
        with mount_readonly(dmg, Path(tmp)) as os_root:
            sp.run([
                sys.executable, "-B", str(APPSYNC_BUILD),
                "--os-root", str(os_root),
                "--output", str(out),
            ], check=True)
    print(f"PASS AppSync 24A446 (R5 Viewport + Spotlight) -> {out}")


if __name__ == "__main__":
    main()
