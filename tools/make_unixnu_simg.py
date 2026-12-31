#!/usr/bin/env python3
"""Create a dual-boot `unixnu`-sized Android sparse image from a full-size userdata-root.simg.

Never modifies the source sparse image. Uses APFS copy-on-write clone (`cp -c`) on macOS so
cloning ~15 GiB is instant and takes ~0 extra disk blocks, then rewrites ONLY the sparse header
`total_blks` and the trailing `FILL(0)` chunk block count to match the exact live
`fastboot getvar partition-size:unixnu` size.

Dual-boot partition requirement:
  unixnu size >= root_bytes (~15.75 GiB) + 64 GiB persistent iPadOS Data + 1 GiB reserve (>= ~81 GiB; 96-128 GiB recommended).
"""
import argparse
import json
import shutil
import struct
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_SRC = ROOT / "build/release-24A446/userdata-root-24A446.simg"
DEFAULT_OUT = ROOT / "build/release-24A446/unixnu-root-24A446.simg"
SPARSE_MAGIC = 0xED26FF3A
CHUNK_RAW = 0xCAC1
CHUNK_FILL = 0xCAC2
MIN_DATA_AND_RESERVE = (64 + 1) * (1 << 30)  # 64 GiB persistent Data + 1 GiB log reserve


def inspect_sparse(path: Path) -> dict:
    size = path.stat().st_size
    with path.open("rb") as f:
        hdr = f.read(28)
        magic, maj, minv, fh_sz, ch_sz, blk_sz, total_blks, total_chunks, crc = struct.unpack("<IHHHHIIII", hdr)
        assert magic == SPARSE_MAGIC and (maj, minv) == (1, 0), f"Bad sparse header: {magic:#x} v{maj}.{minv}"
        assert fh_sz == 28 and ch_sz == 12 and blk_sz == 4096 and crc == 0
        off = fh_sz
        blk = 0
        last = None
        for i in range(total_chunks):
            f.seek(off)
            ctype, res, cblks, csz = struct.unpack("<HHII", f.read(12))
            assert res == 0 and csz >= 12
            if i == total_chunks - 1:
                fill_val = struct.unpack("<I", f.read(4))[0] if ctype == CHUNK_FILL else None
                last = (off, ctype, cblks, csz, blk, fill_val)
            off += csz
            blk += cblks
        assert off == size, f"Truncated sparse file: off={off} size={size}"
        assert blk == total_blks, f"Block mismatch: blk={blk} total_blks={total_blks}"
    return dict(
        size=size,
        blk_sz=blk_sz,
        total_blks=total_blks,
        total_chunks=total_chunks,
        last=last,
    )


def build_unixnu_simg(src_simg: Path, target_bytes: int, out_path: Path, meta_path: Path | None = None) -> None:
    assert src_simg.is_file(), f"Missing source sparse image: {src_simg}"
    assert target_bytes % 4096 == 0, f"target_bytes not 4K aligned: {target_bytes}"

    src_info = inspect_sparse(src_simg)
    last_off, last_type, last_cblks, last_csz, payload_blks, last_fill = src_info["last"]
    payload_bytes = payload_blks * 4096

    if meta_path and meta_path.is_file():
        meta = json.loads(meta_path.read_text())
        root_bytes = int(meta.get("root_bytes") or meta.get("image_bytes") or payload_bytes)
    else:
        root_bytes = payload_bytes

    assert target_bytes >= root_bytes + MIN_DATA_AND_RESERVE, (
        f"unixnu partition too small ({target_bytes / (1<<30):.2f} GiB); "
        f"need >= {(root_bytes + MIN_DATA_AND_RESERVE) / (1<<30):.2f} GiB "
        f"(root + 64 GiB Data + 1 GiB reserve)"
    )

    target_blks = target_bytes // 4096
    new_tail_blks = target_blks - payload_blks
    assert target_blks > root_bytes // 4096 and new_tail_blks > 0

    out_path.parent.mkdir(parents=True, exist_ok=True)
    tmp_path = out_path.with_suffix(".simg.tmp")
    tmp_path.unlink(missing_ok=True)

    # Use APFS CoW clone on macOS (instant, zero extra disk blocks on unmodified chunks).
    res = subprocess.run(["cp", "-c", str(src_simg), str(tmp_path)])
    if res.returncode != 0:
        shutil.copyfile(src_simg, tmp_path)

    with tmp_path.open("r+b") as f:
        if last_type == CHUNK_FILL and last_csz == 16 and last_fill == 0:
            # Rewrite header total_blks and final FILL(0) chunk block count in place.
            f.seek(16)
            f.write(struct.pack("<I", target_blks))
            f.seek(last_off + 4)
            f.write(struct.pack("<I", new_tail_blks))
        else:
            # Source had no trailing FILL(0) chunk (raw root only); append a FILL(0) tail.
            assert target_blks > src_info["total_blks"], (
                f"Source sparse has no trailing FILL(0) chunk and target ({target_blks}) <= source ({src_info['total_blks']})"
            )
            extra_blks = target_blks - src_info["total_blks"]
            f.seek(16)
            f.write(struct.pack("<II", target_blks, src_info["total_chunks"] + 1))
            f.seek(0, 2)
            f.write(struct.pack("<HHIII", CHUNK_FILL, 0, extra_blks, 16, 0))
        f.flush()

    out_info = inspect_sparse(tmp_path)
    assert out_info["total_blks"] == target_blks
    assert out_info["last"][1] == CHUNK_FILL and out_info["last"][5] == 0

    tmp_path.replace(out_path)
    recheck = inspect_sparse(src_simg)
    assert recheck["total_blks"] == src_info["total_blks"]
    print(
        f"PASS {out_path} ({out_path.stat().st_size:,} B, "
        f"target={target_bytes:,} B / {target_blks} blks [{target_bytes / (1<<30):.2f} GiB], "
        f"zero_tail={out_info['last'][2]} blks)"
    )


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--input", type=Path, default=DEFAULT_SRC, help="Source userdata-root sparse image")
    ap.add_argument("--meta", type=Path, default=None, help="Optional userdata-root.json metadata")
    ap.add_argument("--size", required=True, help="Exact unixnu partition size in bytes (decimal or 0x hex, e.g. from fastboot getvar partition-size:unixnu)")
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT, help="Output dual-boot sparse image path")
    args = ap.parse_args()
    size = int(args.size, 0)
    build_unixnu_simg(args.input.resolve(), size, args.out.resolve(), args.meta.resolve() if args.meta else None)


if __name__ == "__main__":
    main()
