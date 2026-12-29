#!/usr/bin/env python3
"""Offline installation report. Never run the app or emit identifiers, paths or signing material."""
import argparse
import io
import json
from pathlib import Path
import plistlib
import re
import shutil
import stat
import subprocess
import tempfile
import unicodedata
import zipfile

MIB = 1 << 20
MAX_BYTES = 1536 * MIB
CODE64 = re.compile(rb"\bMIInstallerErrorDomain\s+Code=64\b")
MISMATCH = re.compile(
    rb"Upgrade's application-identifier entitlement string \(([A-Za-z0-9.-]{1,320})\)"
    rb" does not match installed application's application-identifier string \(([A-Za-z0-9.-]{1,320})\)")
BUNDLE = re.compile(r"[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)+")


def require(condition):
    if not condition:
        raise ValueError("unsafe or unsupported input")


def paths(z):
    # Check the whole archive before writing a file. Include implicit parents
    # in collision checks on case-insensitive and Unicode-normalizing hosts.
    files, nodes, roots, size = [], {}, set(), 0
    require(len(z.infolist()) <= 30000)
    for item in z.infolist():
        name = item.filename
        require(name == item.orig_filename and len(name) <= 1024 and not re.search(r"[\\:\x00-\x1f]", name))
        directory = item.is_dir()
        parts = tuple((name[:-1] if directory else name).split("/"))
        require(len(parts) <= 48 and all(p not in ("", ".", "..") for p in parts))
        kind = stat.S_IFMT(item.external_attr >> 16)
        require(kind in (0, stat.S_IFDIR if directory else stat.S_IFREG))
        require(not item.flag_bits & 1 and item.compress_type in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED))
        require(not directory or not item.file_size)
        size += item.file_size
        require(size <= MAX_BYTES and item.file_size <= 768*MIB and
                item.file_size <= max(MIB, item.compress_size*400))
        for i in range(1, len(parts)+1):
            path = parts[:i]
            key = unicodedata.normalize("NFD", "/".join(path).casefold())
            is_dir = i < len(parts) or directory
            if key in nodes:
                prior, was_dir, explicit = nodes[key]
                require(prior == path and was_dir == is_dir and (i < len(parts) or not explicit))
            else:
                explicit = False
            nodes[key] = path, is_dir, explicit or i == len(parts)
        if len(parts) >= 2 and parts[0] == "Payload" and parts[1].endswith(".app"):
            roots.add(parts[1])
            require(len(parts) > 2 or directory)
            files.append((item, parts[2:]))
    require(len(roots) == 1)
    return roots.pop(), files, size


def unpack(z, dest):
    root, files, size = paths(z)
    require(shutil.disk_usage(dest).free > size + 128*MIB)
    app = dest / root
    app.mkdir(mode=0o700)
    for item, relative in files:
        out = app.joinpath(*relative)
        if item.is_dir():
            out.mkdir(parents=True, exist_ok=True)
            continue
        out.parent.mkdir(parents=True, exist_ok=True)
        with z.open(item) as src, out.open("xb") as dst:
            count = 0
            while block := src.read(MIB):
                count += len(block)
                require(count <= item.file_size)
                dst.write(block)
            require(count == item.file_size)
        out.chmod(0o700 if (item.external_attr >> 16) & 0o111 else 0o600)
    return app


def audit(path):
    require(path.is_file() and path.stat().st_size <= 768*MIB)
    with tempfile.TemporaryDirectory(prefix="opd-ipa-") as tmp:
        with zipfile.ZipFile(path) as z:
            app = unpack(z, Path(tmp))
        info = app / "Info.plist"
        require(info.is_file() and info.stat().st_size <= 2*MIB)
        metadata = plistlib.loads(info.read_bytes())
        bundle = metadata["CFBundleIdentifier"]
        exe = metadata["CFBundleExecutable"]
        require(BUNDLE.fullmatch(bundle) and len(bundle) <= 255)
        require(exe not in (".", "..") and re.fullmatch(r"[^/\\:\x00-\x1f]+", exe) and (app/exe).is_file())

        def codesign(*args):
            return subprocess.run(["/usr/bin/codesign", *args, str(app)], cwd="/",
                                  env={"PATH": "/usr/bin:/bin", "LC_ALL": "C"},
                                  stdin=subprocess.DEVNULL, capture_output=True, timeout=60)

        check = codesign("--verify", "--strict", "--deep")
        display = codesign("--display", "--entitlements", "-", "--xml")
        original = None
        if display.returncode == 0 and display.stdout:
            try:
                original = plistlib.loads(display.stdout).get("application-identifier")
            except (ValueError, AttributeError, plistlib.InvalidFileException):
                pass
        # Entitlements can be inspected even when validation fails. They are
        # then untrusted text and must not be treated as a signing identity.
        result = "verified" if check.returncode == 0 else "verification_failed"
        if check.returncode and b"invalid signature" in check.stderr:
            result = "invalid_signature"
        elif check.returncode and b"not signed" in check.stderr:
            result = "unsigned"
        return bundle, original if isinstance(original, str) and original else None, result


def diagnose(lines, bundle, original, result):
    pairs, matched, skipped = set(), 0, 0
    for line in lines:
        if b"MIInstallerErrorDomain" not in line or not CODE64.search(line):
            continue
        if len(line) > 2*MIB:
            skipped += 1
            continue
        found = False
        for err in CODE64.finditer(line):
            match = MISMATCH.match(line, err.end()+2) if line[err.end():err.end()+2] == b' "' else None
            if not match:
                continue
            attempted, existing = (x.decode("ascii") for x in match.groups())
            if all(v.partition(".")[2] == bundle for v in (attempted,existing)):
                pairs.add((attempted,existing))
                found = True
        matched += int(found)
    def unanimous(values):
        values = set(values)
        return values.pop() if len(values) == 1 else None
    return {"codesign_strict_deep": result,
            "original_entitlement_present": original is not None,
            "original_entitlement_signature_verified": bool(result == "verified" and original),
            "original_matches_bundle": original.partition(".")[2] == bundle if original else None,
            "code64_matched_log_rows": matched, "distinct_identifier_pairs":len(pairs),
            "oversize_code64_rows_skipped": skipped,
            "attempted_matches_existing": unanimous(a == e for a,e in pairs),
            "original_matches_attempted": unanimous(a == original for a,e in pairs) if original else None,
            "original_matches_existing": unanimous(e == original for a,e in pairs) if original else None}


def replay():
    bundle = "example.replay"
    text = (b'Error Domain=MIInstallerErrorDomain Code=64 "Upgrade\'s application-identifier entitlement '
            b'string (new.example.replay) does not match installed application\'s application-identifier '
            b'string (old.example.replay)"')
    r = diagnose([text, text, text.replace(b"64",b"640"), text.replace(b"replay",b"other")],
                 bundle, "old.example.replay", "invalid_signature")
    require(r["code64_matched_log_rows"] == 2 and r["distinct_identifier_pairs"] == 1 and
            r["original_matches_existing"] and not r["original_matches_attempted"] and
            not r["attempted_matches_existing"] and not r["original_entitlement_signature_verified"])
    require(diagnose([text],bundle,None,"unsigned")["original_matches_existing"] is None)
    require(diagnose([],bundle,None,"verified")["attempted_matches_existing"] is None)
    for bad in ("../x", "/x", r"a\b", "info.plist", "Info.plist/sub", "link", "huge"):
        with zipfile.ZipFile(io.BytesIO(), "w") as z:
            z.writestr("Payload/T.app/Info.plist", b"x")
            entry = zipfile.ZipInfo("Payload/T.app/"+bad)
            if bad == "link":
                entry.external_attr = stat.S_IFLNK << 16
            z.writestr(entry, b"x")
            if bad == "huge":
                entry.file_size = MAX_BYTES + 1
            try:
                paths(z)
            except ValueError:
                continue
            raise AssertionError("archive preflight accepted malformed input")
    print("PASS 027 redacted upgrade identity comparison and unsafe archive rejection")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", nargs="?")
    parser.add_argument("--log", type=Path)
    parser.add_argument("--ipa", type=Path)
    args = parser.parse_args()
    if not args.log and not args.ipa:
        replay()
    elif not args.log or not args.ipa or args.out:
        parser.error("choose [build-dir] or --log LOG --ipa IPA")
    else:
        try:
            with args.log.open("rb") as f:
                print(json.dumps(diagnose(f, *audit(args.ipa)), indent=2))
        except Exception:
            raise SystemExit("Diagnostic incomplete: check archive safety, file access and codesign availability.") from None

