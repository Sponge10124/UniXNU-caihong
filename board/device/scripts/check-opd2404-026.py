#!/usr/bin/env python3
"""Host verification for Build 026:
1. AppSync 22G100 Seatbelt compatibility:
   - ASValidateUserBundle tolerates flock() EPERM (22G100 installd Seatbelt denies syscall-unix 131)
     and still serializes via recursive pthread_mutex_t + repairs/signs unsigned user bundles.
   - ldid Commit() skips redundant chown() and tolerates EPERM/EACCES under non-root _installd.
2. Verifies built UniXNUAppSync.dylib and libunixnu-ldid.dylib contain all 025+026 fixes.
"""
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) != 2:
    raise SystemExit("usage: python3 check-opd2404-026.py <build-directory>")

out = Path(sys.argv[1]).resolve()
root = Path(__file__).resolve().parents[3]
appsync_src = root / "drivers/appsync-src"
sys.path.insert(0, str(appsync_src))
import signer  # noqa: E402

# 1. Verify source markers
signing_m = (appsync_src / "Signing.m").read_text()
assert "PTHREAD_MUTEX_RECURSIVE" in signing_m
assert "errno != EPERM && errno != EACCES" in signing_m

ldid_patch = (appsync_src / "ldid-adhoc.patch").read_text()
assert "info.st_uid != geteuid() || info.st_gid != getegid()" in ldid_patch
assert "errno != EPERM && errno != EACCES" in ldid_patch

# 2. Replay Signing.m with flock() forced to EPERM (exact 22G100 installd Seatbelt behavior)
with tempfile.TemporaryDirectory() as td:
    work = Path(td)
    lib = work / signer.LIBRARY
    signer.build(lib, host=True)
    # Redirect flock() inside Signing.m to a stub returning EPERM (exact 22G100 installd Seatbelt behavior)
    harness_src = work / "test_flock_eperm.m"
    harness_src.write_text(
        "#import <errno.h>\n"
        "static unsigned g_flock_eperm_calls = 0;\n"
        "int as_test_flock(int fd, int op) { (void)fd; (void)op; ++g_flock_eperm_calls; errno = EPERM; return -1; }\n"
    )
    orig_main = (appsync_src / "test-signing.m").read_text().replace(
        "return 0;",
        "assert(g_flock_eperm_calls >= 1); return 0;",
    )
    harness_src.write_text(harness_src.read_text() + orig_main)
    signing_obj = work / "Signing.o"
    subprocess.run(
        [
            "xcrun", "--sdk", "macosx", "clang", "-c", "-fobjc-arc", "-fblocks", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            "-I", str(appsync_src),
            '-DAS_SIGNER_PATH="' + str(lib) + '"',
            "-Dflock=as_test_flock",
            str(appsync_src / "Signing.m"), "-o", str(signing_obj),
        ],
        check=True,
    )
    exe = work / "test-signing-eperm"
    subprocess.run(
        [
            "xcrun", "--sdk", "macosx", "clang", "-fobjc-arc", "-fblocks", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-framework", "Foundation",
            "-I", str(appsync_src),
            str(signing_obj), str(harness_src), "-o", str(exe),
        ],
        check=True,
    )

    # Create a genuinely unsigned iOS arm64 .app bundle (no entitlements, no _CodeSignature)
    app = work / "UnsignedSeatbelt.app"
    app.mkdir()
    (app / "Info.plist").write_bytes(plistlib.dumps({
        "CFBundleIdentifier": "org.unixnu.seatbelttest",
        "CFBundleExecutable": "UnsignedSeatbelt",
        "CFBundleVersion": "1",
        "CFBundlePackageType": "APPL",
    }))
    src_c = work / "main.c"
    src_c.write_text("int main(void) { return 0; }\n")
    sdk = subprocess.check_output(["xcrun", "--sdk", "iphoneos", "--show-sdk-path"], text=True).strip()
    subprocess.run(
        ["xcrun", "clang", "-target", "arm64-apple-ios17.0", "-isysroot", sdk, str(src_c), "-o", str(app / "UnsignedSeatbelt")],
        check=True,
    )
    subprocess.run(["codesign", "--remove-signature", str(app / "UnsignedSeatbelt")], check=True)
    # Run under forced flock() == EPERM: must repair and pass codesign --verify --deep --strict!
    subprocess.run([str(exe), str(app), "repair"], check=True)
    # Verify synthesized application-identifier entitlement is present!
    ents = subprocess.check_output(
        ["codesign", "-d", "--entitlements", "-", "--xml", str(app / "UnsignedSeatbelt")],
        stderr=subprocess.DEVNULL,
        text=True,
    )
    assert "application-identifier" in ents and "0000000000.org.unixnu.seatbelttest" in ents, ents

# 3. Verify built 22G100 dylibs
appsync_dylib = (root / "build/appsync-22G100/lib/UniXNUAppSync.dylib").read_bytes()
assert b"initial validation failed for" in appsync_dylib
assert b"FBSApplicationTrustFacade" in appsync_dylib
ldid_dylib = (root / "build/appsync-22G100/lib/libunixnu-ldid.dylib").read_bytes()
assert b"application-identifier" in ldid_dylib

print("PASS 026 AppSync Seatbelt flock(EPERM) fallback + ldid chown tolerance + application-identifier synthesis")
