#!/usr/bin/env python3
"""Extract selected full OTA partitions, verify every blob and the final image.
AOSP update_metadata.proto: https://android.googlesource.com/platform/system/update_engine/+/6d16da40e53720078b2e4f3689dbb296eb325bee
For local ColorOS input only. Mounts no filesystem and touches no device.
"""
import argparse
import bz2
import concurrent.futures
import hashlib
import json
import lzma
from pathlib import Path
import struct
from collections import defaultdict, Counter

def varint(b, i):
    n = 0
    for s in range(0, 70, 7):
        c = b[i]
        i += 1
        n |= (c & 127) << s
        if not c & 128:
            return n, i
    raise ValueError("invalid varint")

def decode(b):
    out = defaultdict(list)
    i = 0
    while i < len(b):
        k, i = varint(b, i)
        field, wire = k >> 3, k & 7
        if not field:
            raise ValueError("invalid field 0")
        if wire == 0:
            x, i = varint(b, i)
        elif wire in (1, 2, 5):
            if wire == 2:
                n, i = varint(b, i)
            else:
                n = 8 if wire == 1 else 4
            if n > len(b) - i:
                raise ValueError("truncated field")
            x = b[i:i+n]
            i += n
        else:
            raise ValueError(f"unexpected wire type {wire}")
        out[field].append(x)
    return out

def val(m, f, d=None):
    values = m.get(f, ())
    if len(values) > 1:
        raise ValueError(f"expected at most one field {f}")
    return values[0] if values else d

def exact(f, n):
    x = f.read(n)
    if len(x) != n:
        raise ValueError(f"truncated file: expected {n} bytes")
    return x

def main():
    a = argparse.ArgumentParser(description=__doc__)
    a.add_argument("payload", type=Path)
    a.add_argument("--out", type=Path)
    a.add_argument("partitions", nargs="*")
    args = a.parse_intermixed_args()
    size = args.payload.stat().st_size
    with args.payload.open("rb") as f:
        magic, version, length, sig = struct.unpack(">4sQQI", exact(f, 24))
        if magic != b"CrAU" or version != 2 or not 0 < length < 64 << 20 or 24 + length + sig > size:
            raise ValueError("unsupported or invalid OTA header")
        m = decode(exact(f, length))
    block = val(m, 3, 4096)
    if block not in (4096, 16384):
        raise ValueError("invalid OTA block size")
    data = 24 + length + sig
    rows = {}
    for raw in m[13]:
        p = decode(raw)
        name = val(p, 1).decode("ascii")
        meta = decode(val(p, 7))
        if name in rows:
            raise ValueError(f"duplicate partition {name}")
        rows[name] = val(meta, 1), val(meta, 2), [decode(op) for op in p[8]]
    if not args.partitions:
        for name, (n, digest, ops) in rows.items():
            print(name, n, digest.hex(), dict(Counter(val(op, 1) for op in ops)))
        return
    if not args.out or set(args.partitions) - {"odm", "vendor", "modem", "bluetooth", "abl", "dtbo", "imagefv", "uefi", "uefisecapp", "vbmeta", "xbl", "xbl_config"}:
        raise ValueError("requires --out and allowlisted firmware partitions only")
    args.out.mkdir(exist_ok=True)
    def extract(name):
        n, digest, ops = rows[name]
        if not n or n % block or len(digest) != 32:
            raise ValueError(f"bad {name} partition metadata")
        completed = args.out / f"{name}.img"
        if completed.exists():
            raise FileExistsError(completed)
        partial = args.out / f"{name}.unverified"
        with args.payload.open("rb") as source, partial.open("x+b") as target:
            target.truncate(n)
            extents = []
            compressed = 0
            for op in ops:
                kind = val(op, 1)
                op_ranges = []
                for raw in op[6]:
                    e = decode(raw)
                    start, count = val(e, 1, 0) * block, val(e, 2) * block
                    if not count or start + count > n:
                        raise ValueError(f"{name}: invalid extent")
                    op_ranges.append((start, count))
                expected = sum(count for _, count in op_ranges)
                if not 0 < expected < 64 << 20:
                    raise ValueError(f"{name}: unexpected op size")
                if kind in (6, 7):
                    if val(op, 3, 0):
                        raise ValueError(f"{name}: unexpected ZERO/DISCARD data")
                    extents.extend(op_ranges)
                    continue
                if kind not in (0, 1, 8):
                    raise ValueError(f"{name}: unsupported op {kind}")
                offset, length = val(op, 2, 0), val(op, 3)
                if not 0 < length < (64 << 20) or data + offset + length > size:
                    raise ValueError(f"{name}: bad blob offset")
                source.seek(data + offset)
                blob = exact(source, length)
                compressed += length
                if hashlib.sha256(blob).digest() != val(op, 8):
                    raise ValueError(f"{name}: blob hash mismatch")
                if kind in (1, 8):
                    d = bz2.BZ2Decompressor() if kind == 1 else lzma.LZMADecompressor(memlimit=64 << 20)
                    blob = d.decompress(blob, max_length=expected + 1)
                    if not d.eof or d.unused_data:
                        raise ValueError(f"{name}: invalid compressed blob")
                if len(blob) > expected:
                    raise ValueError(f"{name}: invalid decoded blob size")
                blob = memoryview(blob)
                for start, count in op_ranges:
                    if blob:
                        target.seek(start)
                        target.write(blob[:count])
                        blob = blob[count:]
                extents.extend(op_ranges)
            end = 0
            for start, count in sorted(extents):
                if start < end:
                    raise ValueError(f"{name}: overlapping extents")
                end = start + count
            target.seek(0)
            actual = hashlib.file_digest(target, "sha256").digest()
            if actual != digest:
                raise ValueError(f"{name}: full image hash mismatch {actual.hex()} != {digest.hex()}")
        partial.rename(completed)
        return dict(name=name, bytes=n, sha256=digest.hex(), blobs=len(ops), compressed_bytes=compressed)
    with concurrent.futures.ThreadPoolExecutor(max_workers=3) as ex:
        print(json.dumps(list(ex.map(extract, dict.fromkeys(args.partitions))), indent=2))

if __name__ == "__main__":
    main()
