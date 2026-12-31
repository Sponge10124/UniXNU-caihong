#!/usr/bin/env python3
"""Extract OPD2404 SM8650 IRIS33 hardware constants & 96 SMMU CB INTIDs from firmware/pad-info/live.dtb
and stage verified signed vpu33_4v.mbn firmware + PadIrisInputs.h."""
import argparse
import json
import sys
from pathlib import Path

WORKSPACE = Path(__file__).resolve().parents[3]
REF_SCRIPTS = WORKSPACE / "upstream/breezeczz-caihong/scripts"
EXPECTED_FW_SHA = "bfedc3257f5e4ebbfd656f3baa0c8b170415e735fdfc540cdd191889aa924e4e"
EXPECTED_FW_SIZE = 2331336


def _find_fw(*candidates: str) -> Path:
    for rel in candidates:
        p = WORKSPACE / rel
        if p.is_file():
            return p
    return WORKSPACE / candidates[0]


def generate(iris_dir: Path, live_dtb: Path | None = None, fw_src: Path | None = None) -> Path:
    sys.path.insert(0, str(REF_SCRIPTS))
    from prepare_pad_touch_inputs import cells, digest, tree
    from prepare_pad_a750_inputs import describe_region, select

    live_dtb = (live_dtb or _find_fw("firmware/pad-info/live.dtb", "board/pad-info/live.dtb")).resolve()
    fw_src = (fw_src or _find_fw("firmware/pad-info/vpu33_4v.mbn", "board/pad-info/vpu33_4v.mbn")).resolve()
    assert live_dtb.is_file(), f"Missing live.dtb: {live_dtb}"
    assert fw_src.is_file(), f"Missing vpu33_4v.mbn: {fw_src}"
    fw_data = fw_src.read_bytes()
    fw_sha = digest(fw_data)
    assert len(fw_data) == EXPECTED_FW_SIZE and fw_sha == EXPECTED_FW_SHA, (len(fw_data), fw_sha)

    nodes = tree(live_dtb.read_bytes())
    phandles = {cells(props["phandle"])[0]: path for path, props in nodes.items() if "phandle" in props}

    path = select(nodes, "qcom,sm8650-vidc-v2")
    (handle,) = cells(nodes[path]["memory-region"])
    reservation = phandles[handle]
    (region,) = describe_region(nodes, reservation)["regions"]
    assert "no-map" in nodes[reservation], "VPU reservation not no-map"
    (vpu_reg,) = describe_region(nodes, path)["regions"]

    contexts = {}
    for label, compat in (("command", "qcom,vidc,cb-ns"), ("pixel", "qcom,vidc,cb-ns-pxl")):
        cb = select(nodes, compat)
        iommu, sid, mask = cells(nodes[cb]["iommus"])
        start, size = cells(nodes[cb]["qcom,iommu-dma-addr-pool"])
        assert cb.startswith(path + "/") and mask == 0 and "dma-coherent" in nodes[cb]
        contexts[label] = dict(sid=sid, base=start, bytes=size, smmu=phandles[iommu])
    assert contexts["command"]["smmu"] == contexts["pixel"]["smmu"]

    cp = select(nodes, "qcom,vidc,cb-sec-non-pxl")
    assert cp.startswith(path + "/") and "qcom,secure-context-bank" in nodes[cp]
    cp_base, cp_bytes = cells(nodes[cp]["qcom,iommu-dma-addr-pool"])

    iommu = nodes[contexts["command"]["smmu"]]
    lines = cells(iommu["interrupts"])
    (global_count,) = cells(iommu["#global-interrupts"])
    assert len(lines) % 3 == 0 and all(lines[n] == 0 and lines[n + 2] == 4 for n in range(0, len(lines), 3))
    bank_interrupts = [32 + line for line in lines[global_count * 3 + 1 :: 3]]
    assert len(bank_interrupts) == 96, len(bank_interrupts)

    assert vpu_reg["base"] == 0x0AA00000 and region["base"] == 0x9BB00000 and region["bytes"] == 0x800000
    assert contexts["command"]["sid"] == 0x1940 and contexts["pixel"]["sid"] == 0x1947

    iris_dir.mkdir(parents=True, exist_ok=True)
    fw_stage = iris_dir / "firmware_root/firmware/qcom/sm8650/caihong/vpu33_4v.mbn"
    fw_stage.parent.mkdir(parents=True, exist_ok=True)
    fw_stage.write_bytes(fw_data)
    assert digest(fw_stage.read_bytes()) == EXPECTED_FW_SHA

    digest_bytes = ", ".join(hex(x) for x in bytes.fromhex(fw_sha))
    interrupts = ", ".join(map(str, bank_interrupts))
    constants = dict(
        FILE_BYTES=len(fw_data),
        REGION_BASE=region["base"],
        REGION_BYTES=region["bytes"],
        VPU_BASE=vpu_reg["base"],
        VPU_BYTES=vpu_reg["bytes"],
        CP_BASE=cp_base,
        CP_BYTES=cp_bytes,
        COMMAND_SID=contexts["command"]["sid"],
        COMMAND_IOVA=contexts["command"]["base"],
        COMMAND_BYTES=contexts["command"]["bytes"],
        PIXEL_SID=contexts["pixel"]["sid"],
        PIXEL_IOVA=contexts["pixel"]["base"],
        PIXEL_BYTES=contexts["pixel"]["bytes"],
    )
    header = (
        "#pragma once\n"
        '#define PAD_IRIS_PATH "/private/var/ngpu/firmware/qcom/sm8650/caihong/vpu33_4v.mbn"\n'
        f"#define PAD_IRIS_SHA256 {{{digest_bytes}}}\n"
        f"#define PAD_IRIS_CB_INTIDS {{{interrupts}}}\n"
        + "".join(f"#define PAD_IRIS_{k} {val:#x}u\n" for k, val in constants.items())
    )
    (iris_dir / "PadIrisInputs.h").write_text(header)
    (iris_dir / "inputs.json").write_text(
        json.dumps(
            dict(
                firmware_sha256=fw_sha,
                firmware_bytes=len(fw_data),
                constants={k: hex(val) for k, val in constants.items()},
                bank_interrupts_count=len(bank_interrupts),
                bank_interrupts_first_last=[bank_interrupts[0], bank_interrupts[-1]],
            ),
            indent=2,
        )
        + "\n"
    )
    print(
        f"PASS generated PadIrisInputs.h (96 CB INTIDs {bank_interrupts[0]}..{bank_interrupts[-1]}, "
        f"VPU={vpu_reg['base']:#x}, region={region['base']:#x}/{region['bytes']:#x}, fw={fw_sha[:16]})"
    )
    return iris_dir / "PadIrisInputs.h"


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out", type=Path, default=WORKSPACE / "build/iris33")
    ap.add_argument("--live-dtb", type=Path, default=None)
    ap.add_argument("--vpu-fw", type=Path, default=None)
    args = ap.parse_args()
    generate(args.out.resolve(), args.live_dtb, args.vpu_fw)


if __name__ == "__main__":
    main()
