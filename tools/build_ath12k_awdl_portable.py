#!/usr/bin/env python3
"""Portable cross-machine builder for OPD2404 WCN7850 Ath12kWifi + Software AWDL static archive.

Zero hardcoded user paths — resolves all sources relative to this script.
Supports:
  --arch arm64e|arm64       (default: arm64e)
  --ios-version 18.3|27.0   (default: 18.3)
  --clean                   (clean build/ath12k-awdl before compiling)

Preserves all verified OPD2404 WCN7850 fixes:
  - factory_cal (bdwlan.elf + regdb.bin) with chip_valid=2 for CaihongOdm
  - WCN7850 single_pdev_only 5 GHz reg_cap fix + cai_peer_phy
  - dp_rx.c peer_id == 0 fix
  - In-kernel station_scan() + CaihongPsk/CaihongOpen fallback when wpa_supplicant is absent
  - Full Software AWDL C ABI (awdl0 + AirDrop verified on hardware)
"""
import argparse
import hashlib
import json
import os
import shlex
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parent
ROOT = TOOLS_DIR.parent
MODULE = ROOT / "drivers/ath12k-wifi-awdl/Ath12kWifi"
PSK_DIR = ROOT / "drivers/ath12k-wifi-awdl/opd2404-psk"


def find_llvm_bin() -> Path:
    for cand in (
        os.environ.get("LLVM_BIN"),
        "/opt/homebrew/opt/llvm/bin",
        "/usr/local/opt/llvm/bin",
    ):
        if cand and (Path(cand) / "llvm-objcopy").is_file():
            return Path(cand)
    brew = shutil.which("brew")
    if brew:
        prefix = subprocess.check_output([brew, "--prefix", "llvm"], text=True).strip()
        p = Path(prefix) / "bin"
        if (p / "llvm-objcopy").is_file():
            return p
    raise SystemExit("ERROR: Homebrew LLVM not found. Install with: brew install llvm (or set LLVM_BIN)")


def once(text: str, old: str, new: str, label: str) -> str:
    n = text.count(old)
    if n != 1:
        raise SystemExit(f"Patch anchor {label} matched {n} times (expected 1)")
    return text.replace(old, new, 1)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--arch", choices=("arm64e", "arm64"), default="arm64e")
    ap.add_argument("--ios-version", default="18.3")
    ap.add_argument("--clean", action="store_true")
    args = ap.parse_args()

    out = ROOT / "build" / f"ath12k-awdl-{args.arch}-ios{args.ios_version}"
    if args.clean and out.exists():
        shutil.rmtree(out)
    raw = out / "raw"
    ov = out / "opd2404"
    ov_inc = ov / "include"
    archive = out / "nw_mainline_awdl.a"
    for d in (out, raw, ov, ov_inc):
        d.mkdir(parents=True, exist_ok=True)

    triple = f"{args.arch}-apple-ios{args.ios_version}"
    clang = subprocess.check_output(["xcrun", "-f", "clang"], text=True).strip()
    resource = subprocess.check_output([clang, "-print-resource-dir"], text=True).strip() + "/include"
    llvm = find_llvm_bin()

    # 0. Ensure Ath12kWifi/out/ is completely prepared for THIS machine's exact path
    expected_common = (MODULE / "deps/linux/drivers/bus/mhi/common.h").resolve()
    actual_common = MODULE / "out/common.h"
    required_prepared = (
        MODULE / "out/ath12k-src/qmi.c",
        MODULE / "out/cfg80211/core.h",
        MODULE / "out/crypto/aes_wrap.h",
        MODULE / "out/mac80211/ieee80211_i.h",
        MODULE / "out/source-identity.json",
    )
    need_prepare = (
        any(not p.exists() for p in required_prepared)
        or not actual_common.exists()
        or actual_common.resolve() != expected_common
    )
    if need_prepare:
        print("[0/3] Preparing Ath12kWifi/out/ source trees for current workspace path...", flush=True)
        subprocess.run(["bash", str(MODULE / "tools/prepare.sh")], cwd=str(MODULE), check=True)

    # 1. nw_abi.h with struct nw_factory_fw & nw_board.factory_cal
    abi_src = (MODULE / "include/nw_abi.h").read_text()
    abi_src = once(
        abi_src,
        "  uint16_t pci_mrrs;                                 /* PCIe Max Read Request Size in bytes (0 = default 512; 128..4096) */\n};",
        "  uint16_t pci_mrrs;                                 /* PCIe Max Read Request Size in bytes (0 = default 512; 128..4096) */\n"
        "  int (*factory_cal)(unsigned board_valid, unsigned chip_valid, uint32_t board, uint32_t chip,\n"
        "                     struct nw_factory_fw *bdf, struct nw_factory_fw *regdb);\n};",
        "nw_abi.h factory_cal",
    )
    abi_src = once(
        abi_src,
        "struct nw_board {",
        "struct nw_factory_fw {\n  char leaf[20];\n  size_t size;\n};\nstruct nw_board {",
        "nw_abi.h nw_factory_fw",
    )
    (ov_inc / "nw_abi.h").write_text(abi_src)

    for fn in ("CaihongPsk.h", "CaihongPsk.inc", "CaihongOpen.h", "CaihongOpen.inc", "nw_crypto.h", "nw_crypto.c"):
        shutil.copyfile(PSK_DIR / fn, ov_inc / fn)

    # 2. lx_rt.c polling deadline
    rt_src = (MODULE / "shim/src/lx_rt.c").read_text()
    rt_src = once(rt_src, "return g_irq_polling && maximum > 1 ? 1 : maximum;", "return maximum;", "lx_rt.c poll")
    ov_rt = ov / "lx_rt.c"
    ov_rt.write_text(rt_src)

    # 3. qmi.c factory_cal + chip_valid=2
    qmi_src = (MODULE / "out/ath12k-src/qmi.c").read_text()
    qmi_src = once(qmi_src, '#include "core.h"\n', '#include "core.h"\n#include "nw_board.h"\n', "qmi.c nw_board.h")
    qmi_src = once(
        qmi_src,
        "int ath12k_qmi_request_target_cap(struct ath12k_base *ab)\n{",
        "static int ath12k_qmi_request_target_cap_ex(struct ath12k_base *ab, unsigned *board_valid, unsigned *chip_valid)\n{",
        "qmi.c target_cap_ex head",
    )
    qmi_src = once(
        qmi_src,
        "\tif (resp.chip_info_valid) {\n\t\tab->qmi.target.chip_id = resp.chip_info.chip_id;\n\t\tab->qmi.target.chip_family = resp.chip_info.chip_family;\n\t}\n\n\tif (resp.board_info_valid)\n\t\tab->qmi.target.board_id = resp.board_info.board_id;\n\telse\n\t\tab->qmi.target.board_id = board_id;",
        "\tif (board_valid) *board_valid = resp.board_info_valid ? 1u : 0u;\n"
        "\tif (chip_valid) *chip_valid = resp.chip_info_valid ? 2u : 0u;\n"
        "\tif (resp.chip_info_valid) {\n\t\tab->qmi.target.chip_id = resp.chip_info.chip_id;\n\t\tab->qmi.target.chip_family = resp.chip_info.chip_family;\n\t}\n\n\tif (resp.board_info_valid)\n\t\tab->qmi.target.board_id = resp.board_info.board_id;\n\telse\n\t\tab->qmi.target.board_id = board_id;",
        "qmi.c target_cap valid flags",
    )
    qmi_src = once(
        qmi_src,
        "out:\n\treturn ret;\n}\n\nstatic int ath12k_qmi_load_file_target_mem(",
        "out:\n\treturn ret;\n}\n\nint ath12k_qmi_request_target_cap(struct ath12k_base *ab)\n{\n\treturn ath12k_qmi_request_target_cap_ex(ab, NULL, NULL);\n}\n\nstatic int ath12k_qmi_load_file_target_mem(",
        "qmi.c target_cap wrapper",
    )
    qmi_src = once(
        qmi_src,
        "static noinline_for_stack\nint ath12k_qmi_load_bdf_qmi(struct ath12k_base *ab,\n\t\t\t    enum ath12k_qmi_bdf_type type)\n{",
        "static noinline_for_stack\nint ath12k_qmi_load_bdf_qmi(struct ath12k_base *ab,\n\t\t\t    enum ath12k_qmi_bdf_type type,\n\t\t\t    const struct nw_factory_fw *fw)\n{",
        "qmi.c load_bdf_qmi sig",
    )
    qmi_src = once(
        qmi_src,
        "\tmemset(&bd, 0, sizeof(bd));\n\n\tswitch (type) {",
        "\tmemset(&bd, 0, sizeof(bd));\n\n"
        "\tif (fw) {\n"
        "\t\tif (!fw->size || fw->size > ab->hw_params->fw.board_size)\n"
        "\t\t\treturn -EINVAL;\n"
        "\t\tif (type != ATH12K_QMI_BDF_TYPE_REGDB && type != ATH12K_QMI_BDF_TYPE_ELF)\n"
        "\t\t\treturn -EINVAL;\n"
        "\t\tfw_entry = ath12k_core_firmware_request(ab, fw->leaf);\n"
        "\t\tif (IS_ERR(fw_entry))\n"
        "\t\t\treturn PTR_ERR(fw_entry);\n"
        "\t\tbd.fw = fw_entry;\n"
        "\t\tbd.data = fw_entry->data;\n"
        "\t\tbd.len = fw_entry->size;\n"
        "\t\tif (bd.len != fw->size) {\n"
        "\t\t\tret = -EINVAL;\n"
        "\t\t\tgoto out;\n"
        "\t\t}\n"
        "\t\tif (type == ATH12K_QMI_BDF_TYPE_ELF) {\n"
        "\t\t\tif (bd.len < SELFMAG || memcmp(bd.data, ELFMAG, SELFMAG) != 0) {\n"
        "\t\t\t\tret = -EINVAL;\n"
        "\t\t\t\tgoto out;\n"
        "\t\t\t}\n"
        "\t\t}\n"
        "\t\tgoto opd2404_have_bd;\n"
        "\t}\n\n"
        "\tswitch (type) {",
        "qmi.c load_bdf_qmi factory fw",
    )
    qmi_src = once(
        qmi_src,
        '\tath12k_dbg(ab, ATH12K_DBG_QMI, "qmi bdf_type %d\\n", type);',
        'opd2404_have_bd:\n\tath12k_dbg(ab, ATH12K_DBG_QMI, "qmi bdf_type %d\\n", type);',
        "qmi.c have_bd label",
    )
    qmi_src = once(
        qmi_src,
        "\tret = ath12k_qmi_request_target_cap(ab);\n"
        "\tif (ret < 0) {\n"
        '\t\tath12k_warn(ab, "qmi failed to req target capabilities:%d\\n", ret);\n'
        "\t\treturn ret;\n"
        "\t}\n\n"
        "\tret = ath12k_qmi_load_bdf_qmi(ab, ATH12K_QMI_BDF_TYPE_REGDB);\n"
        "\tif (ret < 0) {\n"
        '\t\tath12k_warn(ab, "qmi failed to load regdb file:%d\\n", ret);\n'
        "\t\treturn ret;\n"
        "\t}\n\n"
        "\tret = ath12k_qmi_load_bdf_qmi(ab, ATH12K_QMI_BDF_TYPE_ELF);\n"
        "\tif (ret < 0) {\n"
        '\t\tath12k_warn(ab, "qmi failed to load board data file:%d\\n", ret);\n'
        "\t\treturn ret;\n"
        "\t}\n\n"
        "\tif (hw_params->download_calib) {\n"
        "\t\tret = ath12k_qmi_load_bdf_qmi(ab, ATH12K_QMI_BDF_TYPE_CALIBRATION);",
        "\tunsigned board_valid = 0, chip_valid = 0;\n"
        "\tstruct nw_factory_fw bdf_fw = {}, regdb_fw = {};\n"
        "\tconst bool use_cal = nw_board && nw_board->factory_cal;\n"
        "\tret = ath12k_qmi_request_target_cap_ex(ab, &board_valid, &chip_valid);\n"
        "\tif (ret < 0) {\n"
        '\t\tath12k_warn(ab, "qmi failed to req target capabilities:%d\\n", ret);\n'
        "\t\treturn ret;\n"
        "\t}\n\n"
        "\tif (use_cal) {\n"
        "\t\tret = nw_board->factory_cal(board_valid, chip_valid,\n"
        "\t\t                            ab->qmi.target.board_id, ab->qmi.target.chip_id,\n"
        "\t\t                            &bdf_fw, &regdb_fw);\n"
        "\t\tif (ret < 0) {\n"
        '\t\t\tath12k_warn(ab, "stock board calibration not qualified:%d\\n", ret);\n'
        "\t\t\treturn ret;\n"
        "\t\t}\n"
        "\t}\n\n"
        "\tret = ath12k_qmi_load_bdf_qmi(ab, ATH12K_QMI_BDF_TYPE_REGDB, use_cal ? &regdb_fw : NULL);\n"
        "\tif (ret < 0) {\n"
        '\t\tath12k_warn(ab, "qmi failed to load regdb file:%d\\n", ret);\n'
        "\t\treturn ret;\n"
        "\t}\n\n"
        "\tret = ath12k_qmi_load_bdf_qmi(ab, ATH12K_QMI_BDF_TYPE_ELF, use_cal ? &bdf_fw : NULL);\n"
        "\tif (ret < 0) {\n"
        '\t\tath12k_warn(ab, "qmi failed to load board data file:%d\\n", ret);\n'
        "\t\treturn ret;\n"
        "\t}\n\n"
        "\tif (hw_params->download_calib) {\n"
        "\t\tret = ath12k_qmi_load_bdf_qmi(ab, ATH12K_QMI_BDF_TYPE_CALIBRATION, NULL);",
        "qmi.c event_load_bdf",
    )
    ov_qmi = ov / "qmi.c"
    ov_qmi.write_text(qmi_src)

    # 4. mac.c 5 GHz reg_cap + cai_peer_phy
    mac_src = (MODULE / "out/ath12k-src/mac.c").read_text()
    mac_src = once(
        mac_src,
        "\targ->peer_phymode = phymode;\n\tWARN_ON(phymode == MODE_UNKNOWN);",
        "\targ->peer_phymode = phymode;\n"
        "\t{\n\t\textern void cai_peer_phy(unsigned, unsigned);\n"
        "\t\tcai_peer_phy(phymode, def.chan->center_freq);\n\t}\n"
        "\tWARN_ON(phymode == MODE_UNKNOWN);",
        "mac.c cai_peer_phy",
    )
    mac_src = once(
        mac_src,
        "\tif (supported_bands & WMI_HOST_WLAN_5GHZ_CAP) {\n\t\tif (reg_cap->high_5ghz_chan >= ATH12K_MIN_6GHZ_FREQ) {",
        "\tif (supported_bands & WMI_HOST_WLAN_5GHZ_CAP) {\n"
        "\t\tif (ab->hw_params->single_pdev_only) {\n"
        "\t\t\tphy_id = ath12k_get_phy_id(ar, WMI_HOST_WLAN_5GHZ_CAP);\n"
        "\t\t\treg_cap = &ab->hal_reg_cap[phy_id];\n"
        "\t\t}\n\n"
        "\t\tif (reg_cap->high_5ghz_chan >= ATH12K_MIN_6GHZ_FREQ) {",
        "mac.c 5GHz reg_cap head",
    )
    mac_src = once(
        mac_src,
        "\t\t\tif (ab->hw_params->single_pdev_only) {\n\t\t\t\tphy_id = ath12k_get_phy_id(ar, WMI_HOST_WLAN_5GHZ_CAP);\n\t\t\t\treg_cap = &ab->hal_reg_cap[phy_id];\n\t\t\t}\n",
        "",
        "mac.c 5GHz reg_cap dedup",
    )
    # Tag only the private AWDL data skb allocated by ath12k. Keep completion
    # handling independent of the lifetime of the peer, the vif and the radio.
    mark = "skb_cb->flags = ATH12K_SKB_AWDL_DP | (raw_encap ? ATH12K_SKB_AWDL_RAW : 0);"
    mac_src = once(mac_src, mark,
                   mark + "\n\textern u32 nw_awdl_submission_ticket(void);\n"
                   "\tskb->mark = nw_awdl_submission_ticket();", "AWDL data ticket")
    tx_file = MODULE / "out/ath12k-src/wifi7/dp_tx.c"
    tx_src = tx_file.read_text()
    for site, result in (("nw_awdl_hw_dp_tx_compl_hook(ts->acked", "ts->acked"),
                         ("nw_awdl_hw_dp_tx_compl_hook(\n\t\t\tts->status ==",
                          "ts->status == HAL_WBM_TQM_REL_REASON_FRAME_ACKED")):
        tx_src = once(tx_src, site,
                      "extern void nw_awdl_tx_result(u32, int);\n"
                      f"\t\tnw_awdl_tx_result(msdu->mark, {result});\n\t\t" + site,
                      "AWDL peer completion " + result)
    ov_tx = ov / "wifi7_dp_tx.c"
    ov_tx.write_text(tx_src)
    wmi_file = MODULE / "out/ath12k-src/wmi.c"
    tag = "if (is_awdl_dp) {\n\t\textern void nw_awdl_mgmt_tx_compl_hook"
    ov_wmi = ov / "wmi.c"
    ov_wmi.write_text(once(wmi_file.read_text(), tag,
                           "if (is_awdl_dp) {\n"
                           "\t\textern void nw_awdl_rescue_complete(u32);\n"
                           "\t\tif (msdu->len >= 24 && msdu->data[0] == 0x08 && !(msdu->data[4] & 1))\n"
                           "\t\t\tnw_awdl_rescue_complete(status);\n"
                           "\t\textern void nw_awdl_mgmt_tx_compl_hook", "AWDL recovery feedback"))
    ov_mac = ov / "mac.c"
    ov_mac.write_text(mac_src)

    # 5. dp_rx.c peer_id == 0
    dprx_src = (MODULE / "out/ath12k-src/dp_rx.c").read_text()
    dprx_src = once(
        dprx_src,
        "\tif (rxcb->peer_id)\n\t\tpeer = ath12k_dp_link_peer_find_by_peerid(dp_pdev, rxcb->peer_id);",
        "\tif (rxcb->peer_id < ATH12K_DP_PEER_ID_INVALID)\n\t\tpeer = ath12k_dp_link_peer_find_by_peerid(dp_pdev, rxcb->peer_id);",
        "dp_rx.c peer_id==0",
    )
    ov_dprx = ov / "dp_rx.c"
    ov_dprx.write_text(dprx_src)

    # 6. nw_cfg80211_control.c station_scan + PSK EAPOL fallback
    ctl_src = (MODULE / "src/nw_cfg80211_control.c").read_text()
    ctl_src = once(
        ctl_src,
        "int nw_cfg80211_event_send(struct nw_control_builder *builder) {\n"
        "  struct nw_control_view view;\n"
        "  if (nw_control_decode(builder->bytes, builder->length, &view)) return -EINVAL;\n"
        "  if (view.header.session != owner || view.header.generation != generation) return NW_CONTROL_STALE;\n"
        "  if (observer.event) observer.event(view.header.operation, view.header.status, &view);\n"
        "  return owner ? nw_wifi_control_publish(owner, builder->bytes, builder->length) : NW_CONTROL_NOT_READY;\n"
        "}",
        "static int station_scan(const struct nw_control_view *view);\n"
        "int nw_cfg80211_event_send(struct nw_control_builder *builder) {\n"
        "  struct nw_control_view view;\n"
        "  if (nw_control_decode(builder->bytes, builder->length, &view)) return -EINVAL;\n"
        "  if (view.header.session != owner || view.header.generation != generation) return NW_CONTROL_STALE;\n"
        "  if (!owner && view.header.operation == NW_CONTROL_SCAN_REQUEST)\n"
        "    return station_scan(&view);\n"
        "  if (observer.event) observer.event(view.header.operation, view.header.status, &view);\n"
        "  return owner ? nw_wifi_control_publish(owner, builder->bytes, builder->length) : NW_CONTROL_NOT_READY;\n"
        "}",
        "nw_cfg80211_control.c event_send station_scan",
    )
    ctl_src = once(
        ctl_src,
        "    if (!channel) { kfree(request); return -EINVAL; }",
        "    if (!channel) { if (!owner) continue; kfree(request); return -EINVAL; }",
        "nw_cfg80211_control.c scan unknown channel",
    )
    ctl_src = once(
        ctl_src,
        "bool cfg80211_rx_control_port(struct net_device *dev, struct sk_buff *skb, bool unencrypted, int link_id) {\n"
        "  if (dev != primary || !owner || link_id >= 0 || !skb_mac_header_was_set(skb) ||\n"
        "      skb->protocol != cpu_to_be16(ETH_P_PAE) || skb->len < 4 || skb->len > 4096) return false;\n"
        "  const struct ethhdr *ethernet = (const void *)skb_mac_header(skb);",
        "bool cfg80211_rx_control_port(struct net_device *dev, struct sk_buff *skb, bool unencrypted, int link_id) {\n"
        "  if (dev != primary || link_id >= 0 || !skb_mac_header_was_set(skb) ||\n"
        "      skb->protocol != cpu_to_be16(ETH_P_PAE) || skb->len < 4 || skb->len > 4096) return false;\n"
        "  const struct ethhdr *ethernet = (const void *)skb_mac_header(skb);\n"
        "  if (!owner) {\n"
        "    extern bool cai_client_input(const u8 *, struct sk_buff *);\n"
        "    return cai_client_input(ethernet->h_source, skb);\n"
        "  }",
        "nw_cfg80211_control.c rx_control_port",
    )
    ctl_src = once(
        ctl_src,
        "void cfg80211_control_port_tx_status(struct wireless_dev *wdev, u64 cookie, const u8 *frame, size_t length, bool ack, gfp_t gfp) {\n"
        "  (void)gfp;\n"
        "  if (!primary || wdev != primary->ieee80211_ptr || length < ETH_HLEN || length > 4110) return;",
        "void cfg80211_control_port_tx_status(struct wireless_dev *wdev, u64 cookie, const u8 *frame, size_t length, bool ack, gfp_t gfp) {\n"
        "  (void)gfp;\n"
        "  if (!primary || wdev != primary->ieee80211_ptr || length < ETH_HLEN || length > 4110) return;\n"
        "  if (!owner) return;",
        "nw_cfg80211_control.c tx_status",
    )
    ctl_src += (
        "\n// Broadcast discovery without wpa_supplicant. cfg80211 still filters disabled/no-IR channels.\n"
        "static int station_scan(const struct nw_control_view *view) {\n"
        "  if (!radio_enabled || !primary || !primary->registered ||\n"
        "      (view->attributes & ~(((uint64_t)1 << NW_CONTROL_ATTR_SCAN_FREQUENCIES) | ((uint64_t)1 << NW_CONTROL_ATTR_SSID))))\n"
        "    return NW_CONTROL_NOT_READY;\n"
        "  if (observer.before_sta_scan) observer.before_sta_scan();\n"
        "  struct cfg80211_registered_device *rdev = wiphy_to_rdev(primary->ieee80211_ptr->wiphy);\n"
        "  u8 bytes[384], wildcard[33] = {};\n"
        "  struct nw_control_builder b;\n"
        "  struct nw_control_view probe;\n"
        "  size_t n;\n"
        "  const void *mhz = nw_control_get(view, NW_CONTROL_ATTR_SCAN_FREQUENCIES, &n);\n"
        "  if (nw_control_begin(&b, bytes, sizeof(bytes), NW_CONTROL_REQUEST, NW_CONTROL_SCAN, 1, 0, generation, 0) ||\n"
        "      nw_control_put(&b, NW_CONTROL_ATTR_SCAN_SSIDS, wildcard, sizeof(wildcard)) ||\n"
        "      (n && nw_control_put(&b, NW_CONTROL_ATTR_SCAN_FREQUENCIES, mhz, n)) ||\n"
        "      nw_control_decode(bytes, b.length, &probe)) return NW_CONTROL_INVALID;\n"
        "  extern void cai_station_trace(unsigned, int, unsigned);\n"
        "  rtnl_lock();\n"
        "  int result = dev_open(primary, NULL);\n"
        "  static int last = -999;\n"
        "  if (last != result) { cai_station_trace(101, result, 0); last = result; }\n"
        "  if (!result) {\n"
        "    wiphy_lock(&rdev->wiphy);\n"
        "    result = scan(rdev, &probe);\n"
        "    static int prior = -999;\n"
        "    if (prior != result) { cai_station_trace(102, result, 0); prior = result; }\n"
        "    wiphy_unlock(&rdev->wiphy);\n"
        "  }\n"
        "  rtnl_unlock();\n"
        "  return common_error(result);\n"
        "}\n"
    )
    ov_ctl = ov / "nw_cfg80211_control.c"
    ov_ctl.write_text(ctl_src)

    # 7. nw_mainline.c 5 GHz +20 dB pref + CaihongPsk/Open fallback
    ml_src = (MODULE / "src/nw_mainline.c").read_text()
    ml_src = once(
        ml_src,
        "  int best_signal = -200;\n"
        "  for (unsigned i = 0; i < bss_count; i++) {\n"
        "    const struct nw_bss_info *bss = &bsses[i];\n"
        "    if (bss->ssid_len != length || memcmp(bss->ssid, ssid, length) ||\n"
        "        (address && !ether_addr_equal(address, bss->bssid)) || bss->signal_dbm <= best_signal) continue;\n"
        "    best_signal = bss->signal_dbm; ui.frequency = bss->freq_mhz;\n"
        "  }",
        "  int best_score = -400;\n"
        "  for (unsigned i = 0; i < bss_count; i++) {\n"
        "    const struct nw_bss_info *bss = &bsses[i];\n"
        "    if (bss->ssid_len != length || memcmp(bss->ssid, ssid, length) ||\n"
        "        (address && !ether_addr_equal(address, bss->bssid))) continue;\n"
        "    int score = bss->signal_dbm;\n"
        "    if (!address && bss->freq_mhz >= 4900 && bss->signal_dbm >= -78) score += 20;\n"
        "    if (score <= best_score) continue;\n"
        "    best_score = score; ui.frequency = bss->freq_mhz;\n"
        "  }",
        "nw_mainline.c 5GHz pref",
    )
    ml_src = once(
        ml_src,
        "void nw_wifi_disconnect(void) {\n"
        "  lx_shared_spin_lock(&boundary_lock); memzero_explicit(&ui, sizeof(ui)); ui.operation = NW_CONTROL_DISCONNECT_REQUEST;\n"
        "  join_waiting = false; active_scan_unscoped = false; memzero_explicit(&queued_scan, sizeof(queued_scan));\n"
        "  if (scan_waiting) { scan_waiting = false; scan_ack_pending = true; }\n"
        "  clear_connection(radio.enabled ? NW_STA_IDLE : NW_STA_OFF); epoch++;\n"
        "  sync_p2p_coex_locked(); request_p2p_preempt_locked(NW_ROC_END_PREEMPT_ROAM);\n"
        "  lx_shared_spin_unlock(&boundary_lock);\n"
        "}",
        "static bool disconnect_station(bool stalled, unsigned expected) {\n"
        "  lx_shared_spin_lock(&boundary_lock);\n"
        "  if (stalled && (status.state != NW_STA_UP || epoch != expected || radio.pending || ui.operation || stopping)) {\n"
        "    lx_shared_spin_unlock(&boundary_lock); return false;\n"
        "  }\n"
        "  memzero_explicit(&ui, sizeof(ui)); ui.operation = NW_CONTROL_DISCONNECT_REQUEST;\n"
        "  join_waiting = false; active_scan_unscoped = false; memzero_explicit(&queued_scan, sizeof(queued_scan));\n"
        "  if (scan_waiting) { scan_waiting = false; scan_ack_pending = true; }\n"
        "  clear_connection(radio.enabled ? NW_STA_IDLE : NW_STA_OFF); epoch++;\n"
        "  sync_p2p_coex_locked(); request_p2p_preempt_locked(NW_ROC_END_PREEMPT_ROAM);\n"
        "  lx_shared_spin_unlock(&boundary_lock);\n"
        "  return true;\n"
        "}\n"
        "void nw_wifi_disconnect(void) { disconnect_station(false, 0); }\n"
        "unsigned cai_link_epoch(void) {\n"
        "  lx_shared_spin_lock(&boundary_lock); unsigned value = epoch; lx_shared_spin_unlock(&boundary_lock); return value;\n"
        "}\n"
        "bool cai_drop_stalled(unsigned expected) { return disconnect_station(true, expected); }",
        "nw_mainline.c cai_link_epoch/drop_stalled",
    )
    ml_src = once(
        ml_src,
        "void nw_mainline_run(void) {",
        'extern void cai_station_trace(unsigned,int,unsigned);\n#include "CaihongPsk.inc"\n#include "CaihongOpen.inc"\nvoid nw_mainline_run(void) {',
        "nw_mainline.c include CaihongPsk/Open",
    )
    ml_src = once(
        ml_src,
        "  if (power_pending) {\n    int result = nw_cfg80211_set_power(power_enabled);",
        "  if (power_pending) {\n    psk_reset();\n    int result = nw_cfg80211_set_power(power_enabled);",
        "nw_mainline.c psk_reset on power",
    )
    ml_src = once(
        ml_src,
        "  if (power_changing) { memzero_explicit(&pending, sizeof(pending)); nw_mainline_poll(); return; }\n"
        "  if (pending.operation) {",
        "  if (power_changing) { memzero_explicit(&pending, sizeof(pending)); nw_mainline_poll(); return; }\n"
        "  struct net_device *cai_dev = nw_cfg80211_primary();\n"
        "  if (pending.operation == NW_CONTROL_JOIN_REQUEST || pending.operation == NW_CONTROL_DISCONNECT_REQUEST) {\n"
        "    struct nw_control_stats ctl = {};\n"
        "    nw_wifi_control_stats_get(&ctl);\n"
        "    if (!ctl.active_session) {\n"
        "      if (pending.operation == NW_CONTROL_JOIN_REQUEST && cai_dev && cai_dev->ieee80211_ptr) {\n"
        "        struct cfg80211_registered_device *r = wiphy_to_rdev(cai_dev->ieee80211_ptr->wiphy);\n"
        "        if (READ_ONCE(r->scan_req) || READ_ONCE(r->scan_msg)) {\n"
        "          memzero_explicit(&pending, sizeof(pending)); nw_mainline_poll(); return;\n"
        "        }\n"
        "      }\n"
        "      before_begin_attempt();\n"
        "      int rc = open_request(cai_dev, &pending);\n"
        "      bool failed = false;\n"
        "      lx_shared_spin_lock(&boundary_lock);\n"
        "      if (!memcmp(&ui, &pending, sizeof(ui))) {\n"
        "        memzero_explicit(&ui, sizeof(ui));\n"
        "        if (rc && join_waiting) {\n"
        "          failed = true; join_waiting = false; clear_connection(NW_STA_IDLE); status.result = NW_RES_FAILED;\n"
        "        }\n"
        "      }\n"
        "      sync_p2p_coex_locked();\n"
        "      lx_shared_spin_unlock(&boundary_lock);\n"
        "      cai_station_trace(300, rc, pending.operation);\n"
        "      if (failed && nw_events.connect_done) nw_events.connect_done(NW_RES_FAILED);\n"
        "      memzero_explicit(&pending, sizeof(pending)); nw_mainline_poll(); return;\n"
        "    }\n"
        "  }\n"
        "  psk_poll(cai_dev);\n"
        "  if ((!protected_join || keys.stage == 4) && cai_dev && cai_dev->carrier && cai_dev->ieee80211_ptr->connected &&\n"
        "      ether_addr_equal(cai_dev->ieee80211_ptr->u.client.connected_addr, open_peer)) {\n"
        "    lx_shared_spin_lock(&boundary_lock);\n"
        "    bool is_ready = join_waiting && status.state == NW_STA_KEYS && ether_addr_equal(status.bssid, open_peer) && !radio.pending && !ui.operation;\n"
        "    if (is_ready) { join_waiting = false; status.state = NW_STA_UP; status.result = NW_RES_OK; sync_p2p_coex_locked(); }\n"
        "    lx_shared_spin_unlock(&boundary_lock);\n"
        "    if (is_ready && nw_events.connect_done) nw_events.connect_done(NW_RES_OK);\n"
        "  }\n"
        "  if (pending.operation) {",
        "nw_mainline.c CaihongOpen/Psk dispatch",
    )
    ml_src = once(
        ml_src,
        "void nw_mainline_shutdown(void) {\n  lx_shared_spin_lock(&boundary_lock);",
        "void nw_mainline_shutdown(void) {\n  psk_reset();\n  lx_shared_spin_lock(&boundary_lock);",
        "nw_mainline.c shutdown psk_reset",
    )
    ov_ml = ov / "nw_mainline.c"
    ov_ml.write_text(ml_src)

    flags = [
        "-target", triple, "-mkernel", "-Oz", "-mno-outline", "-g0",
        "-ffreestanding", "-fno-builtin", "-fno-common", "-fno-strict-aliasing", "-fwrapv",
        "-fno-stack-protector", "-Wno-incompatible-pointer-types", "-Wno-error",
        "-fno-delete-null-pointer-checks", "-mgeneral-regs-only", "-momit-leaf-frame-pointer",
        "-std=gnu11", "-w",
        f"-fmacro-prefix-map={MODULE}=Ath12kWifi",
        "-DCONFIG_ATH12K_DEBUG", "-DCONFIG_CFG80211=1", "-DCONFIG_MAC80211=1",
        "-DCONFIG_MAC80211_STA_HASH_MAX_SIZE=0", '-DCONFIG_MAC80211_RC_DEFAULT=""',
        "-nostdinc", "-isystem", str(MODULE / "shim/libc"), "-isystem", resource,
        "-include", "lx_pci.h",
        "-I", str(ov_inc),
        "-I", str(MODULE / "shim/include"), "-I", str(MODULE / "include"),
        "-I", str(MODULE / "out/pinned"), "-I", str(MODULE / "src"),
        "-I", str(MODULE / "out"),
    ]
    trees = {
        "ath12k": ["-I", str(MODULE / "out/ath12k-src"), "-I", str(MODULE / "out/ath12k-src/wifi7")],
        "mhi": ["-I", str(MODULE / "out/mhi-src")],
        "qmi": ["-I", str(MODULE / "out/os-src")],
        "mac80211": ["-I", str(MODULE / "out/mac80211")],
        "cfg80211": ["-I", str(MODULE / "out/cfg80211")],
        "generated": ["-I", str(MODULE / "out/cfg80211")],
        "crypto": ["-I", str(MODULE / "shim/crypto"), "-I", str(MODULE / "out/crypto")],
    }
    override_map = {
        tx_file: ov_tx,
        wmi_file: ov_wmi,
        MODULE / "shim/src/lx_rt.c": ov_rt,
        MODULE / "out/ath12k-src/qmi.c": ov_qmi,
        MODULE / "out/ath12k-src/mac.c": ov_mac,
        MODULE / "out/ath12k-src/dp_rx.c": ov_dprx,
        MODULE / "src/nw_cfg80211_control.c": ov_ctl,
        MODULE / "src/nw_mainline.c": ov_ml,
    }

    jobs = []
    for line in (MODULE / "tools/sources.txt").read_text().splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        tree, _, name = line.partition(":") if ":" in line else ("", "", line)
        if tree == "ath12k":
            src = MODULE / "out/ath12k-src" / name
        elif tree == "mhi":
            src = MODULE / "out/mhi-src" / name
        elif tree == "qmi":
            src = MODULE / "out/os-src" / name
        elif tree in ("mac80211", "cfg80211", "crypto"):
            src = MODULE / "out" / tree / name
        elif tree == "generated":
            src = MODULE / "out" / name
        else:
            src = MODULE / name
        obj = out / (("w7_" if "/wifi7/" in str(src) else tree + "_" if tree else "") + src.stem + ".o")
        extra = trees.get(tree, trees["ath12k"] if name.startswith("src/") else [])
        if name.startswith("src/nw_cfg80211_"):
            extra = trees["cfg80211"]
        if name == "src/nw_mainline.c":
            extra = [*trees["ath12k"], *trees["cfg80211"]]
        if name == "src/nw_fils.c":
            extra = trees["mac80211"]
        if name == "src/nw_crypto_mac80211.c":
            extra = trees["crypto"] + trees["mac80211"]
        if tree == "crypto" and name == "aes-siv.c":
            extra = [*extra, "-Daes_siv_encrypt=nw_aes_siv_encrypt", "-Daes_siv_decrypt=nw_aes_siv_decrypt"]
        # Preserve quoted-header precedence when compiling the overlay.
        # wifi7/hal.h and wifi7/dp_tx.h differ from their parent headers.
        if src == tx_file:
            extra = ["-iquote", str(tx_file.parent), *extra]
        src = override_map.get(src, src)
        jobs.append((src, obj, extra))

    print(f"[1/3] Compiling {len(jobs)} Ath12kWifi + AWDL units ({triple}, -Oz -mno-outline)...", flush=True)

    def parse_depfile(dep_path: Path):
        if not dep_path.is_file():
            return None
        text = dep_path.read_text(errors="replace").replace("\\\n", " ")
        if ":" not in text:
            return None
        rhs = text.split(":", 1)[1]
        out = []
        for tok in shlex.split(rhs):
            p = Path(tok)
            if not p.is_file():
                return None
            out.append(p)
        return out

    def hash_inputs(paths):
        h = hashlib.sha256()
        for p in sorted({str(Path(x).resolve()) for x in paths}):
            h.update(p.encode())
            h.update(b"\0")
            h.update(Path(p).read_bytes())
            h.update(b"\0")
        return h.hexdigest()

    def build_one(job):
        src, obj, extra = job
        raw_obj = raw / obj.name
        deps = raw_obj.with_suffix(".d")
        ident = raw_obj.with_suffix(".inputs.json")
        cmd = [clang, "-c", *extra, *flags, "-MD", "-MF", str(deps), str(src), "-o", str(raw_obj)]
        if raw_obj.exists() and ident.exists():
            rec = json.loads(ident.read_text())
            dep_files = parse_depfile(deps)
            if (dep_files is not None and
                rec.get("command") == cmd and
                rec.get("inputs_sha256") == hash_inputs([src, *dep_files]) and
                rec.get("object_sha256") == hashlib.sha256(raw_obj.read_bytes()).hexdigest()):
                return raw_obj
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            sys.stderr.write(f"FAILED {src}:\n{r.stderr}\n")
            raise SystemExit(1)
        dep_files = parse_depfile(deps) or [src]
        ident.write_text(json.dumps({
            "command": cmd,
            "inputs_sha256": hash_inputs([src, *dep_files]),
            "object_sha256": hashlib.sha256(raw_obj.read_bytes()).hexdigest(),
        }) + "\n")
        return raw_obj

    with ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 4)) as pool:
        raw_objects = list(pool.map(build_one, jobs))

    print("[2/3] Renaming internal globals -> _nwk_* (keeping STA + AWDL + OPD2404 ABI)...", flush=True)
    keep = {
        "_nw_wifi_start", "_nw_wifi_step", "_nw_wifi_stop", "_nw_wifi_stats", "_nw_wifi_set_events",
        "_nw_wifi_scan", "_nw_wifi_scan_frequencies", "_nw_wifi_bss_count", "_nw_wifi_bss_get",
        "_nw_wifi_connect", "_nw_wifi_disconnect", "_nw_wifi_teardown_pending", "_nw_wifi_tx",
        "_nw_wifi_tx_packet", "_nw_wifi_tx_packet_ex", "_nw_wifi_tx_queue_configure",
        "_nw_wifi_tx_queue_stats_get", "_nw_wifi_status_get", "_nw_wifi_channels_get",
        "_nw_wifi_where", "_nw_wifi_power", "_nw_wifi_m3_request", "_nw_wifi_m3_state",
        "_nw_wifi_link_state", "_nw_wifi_tx_reasons", "_nw_wifi_diag_summary", "_nw_wifi_country_get",
        "_nw_wifi_buffer_stats_get", "_nw_wifi_buffer_pool_configure", "_nw_wifi_buffer_pool_trim",
        "_nw_wifi_irq_mode", "_nw_wifi_irq_pending", "_nw_wifi_wait_ms", "_nw_wifi_poll",
        "_nw_wifi_control_transport_set", "_nw_wifi_control_attach", "_nw_wifi_control_detach",
        "_nw_wifi_control_receive", "_nw_wifi_control_writable", "_nw_wifi_control_stats_get",
        "_nw_wifi_set_platform",
        "_nw_wifi_awdl_set_events", "_nw_wifi_awdl_configure", "_nw_wifi_awdl_tx",
        "_nw_wifi_awdl_status_get", "_nw_wifi_awdl_set_chanseq", "_nw_wifi_awdl_sleep_quiesce",
        "_nw_wifi_awdl_tx_action", "_nw_wifi_awdl_set_service_tlvs",
        "_nw_awdl_set_offchan_tx_params", "_nw_awdl_get_offchan_tx_params",
        "_nw_awdl_set_dp_mode", "_nw_awdl_get_dp_mode", "_nw_awdl_get_dp_stats",
        "_cai_link_epoch", "_cai_drop_stalled", "_cai_client_input",
    }
    objs = [o for _, o, _ in jobs]
    names = set()
    for o in raw_objects:
        r = subprocess.run([str(llvm / "llvm-nm"), "-g", "--defined-only", str(o)], check=True, capture_output=True, text=True)
        for line in r.stdout.splitlines():
            parts = line.split()
            if len(parts) == 3 and parts[2] not in keep:
                names.add(parts[2])

    mapping = out / "rename.txt"
    mapping.write_text("".join(f"{n} _nwk{n}\n" for n in sorted(names)))

    def rename_one(o):
        shutil.copyfile(raw / o.name, o)
        subprocess.run([str(llvm / "llvm-objcopy"), f"--redefine-syms={mapping}", str(o)], check=True)

    with ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 4)) as pool:
        list(pool.map(rename_one, objs))

    print(f"[3/3] Archiving {archive}...", flush=True)
    archive.unlink(missing_ok=True)
    subprocess.run(["xcrun", "ar", "rcs", str(archive), *[str(o) for o in objs]], check=True)

    defined = subprocess.check_output(["nm", "-g", "--defined-only", str(archive)], text=True)
    def_syms = {l.split()[-1] for l in defined.splitlines() if len(l.split()) == 3}
    missing = keep - def_syms
    assert not missing, f"Missing expected symbols: {sorted(missing)}"
    print(f"PASS {archive} ({archive.stat().st_size:,} B, {len(objs)} objs)")


if __name__ == "__main__":
    main()
