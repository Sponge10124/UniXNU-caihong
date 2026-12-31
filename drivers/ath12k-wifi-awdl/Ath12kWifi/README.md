# Ath12kWifi

Qualcomm WCN7850 Wi-Fi driver for XNU (Linux `ath12k` + `mac80211`/`cfg80211` port with `wpa_supplicant` 2.12).

- Supports 2.4/5/6 GHz STA, `awdl0`/AirDrop, MHI M3 platform sleep, 70x fast channel-filtered scanning (per-scan 11D stall disabled with passive 802.11d country learning), per-radio regulatory ranges, BDF fallback, and link PHY/MCS/NSS/BW telemetry.
- `tools/source-lock.json` pins upstream sources; `tools/fetch-sources.py` and `tools/prepare.sh` fetch and patch into `deps/` and `out/`.

Build and interface details: [documentation](https://unixnu.com/drivers/ath12k-wifi). Component sources and dependencies: [catalog](https://unixnu.com/reference/components).

## OPD2404 AWDL transport

The OPD2404 portable build puts a peer generation ticket on AWDL hardware data submissions. In mode 4, after three failed completions for the same peer, the next eligible unicast IPv6 TCP packet can use non-aggregated transmission once. This path requires a recent submission and a short queue. It waits at least 250 ms between attempts. A synchronous rejection restores the original QoS frame for the ordinary path.

在工程根目录运行 `python3 -B board/device/scripts/check-opd2404-awdl-036.py` 可离线回放对端隔离、失败恢复和扫描缓存。追加构建目录可检查入包的静态库及内核标记。日志中 `cai-awdl36` 的计数仅反映驱动确认与提交状态，实际传输结果还需对照两端。
