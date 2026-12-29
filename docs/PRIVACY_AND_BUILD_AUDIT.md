# 隐私清理、专有文件剥离与可构建性审计报告

本报告记录将本地开发工作区整理为可公开上传 GitHub 的仓库时执行的所有脱敏、剥离与可移植化改造。

## 1. 已彻底移除的隐私与个人资产

| 类别 | 处理方式 |
| :--- | :--- |
| 本机用户绝对路径 | 全部改写为基于 `Path(__file__).resolve()` 的相对路径；清理 `Ath12kWifi/out/`、`board/device/build/`、`__pycache__/` 与历史构建缓存 |
| 个人设备序列号与调试串口/ADB ID | 移除 `board/hardware-info/`；`board.toml` 与 `pack-opd2404-*.py` 改为占位符 `OPD240400001`（支持 `OPD_SERIAL_NUMBER` 环境变量）；`linux-busybox` 改为 `<DEVICE_SERIAL>` |
| 个人 ECID / UDID (`chip-id`) | 移除 `board/hardware-info/chip-id`；打包脚本改为读取 `UNIXNU_UNIQUE_CHIP_ID`（默认 `00000001`，与官方 `UniXNU-sheng` 一致） |
| 个人真实 Wi-Fi / 蓝牙 MAC 地址 | 移除 `pack-opd2404-22G100.py` 中的硬编码 MAC，改为由 `OPD_WIFI_MAC` / `OPD_BT_MAC` 传入或基于 `UNIXNU_UNIQUE_CHIP_ID` 派生 `02:xx:xx:xx:xx:xx` 本地管理地址 |
| 个人截图、实机日志与构建记录 | 排除所有 `.png` / `.jpg` / `.heic` 截图、`docs/build-logs/`、`build/` 与 `.cache/` |

## 2. 已剥离的专有固件与官方镜像（参照 `UniXNU-sheng`）

| 剥离项 | 替代方案 |
| :--- | :--- |
| Apple IPSW (`*.ipsw`, `*.dmg`, `*.aea`) | 保留 `ipsw/README.txt`，由用户自行下载官方 `iPad_Pro_M4_18.6.2_22G100_Restore.ipsw` |
| Qualcomm / OnePlus 专有固件 (`SILICIUM_UEFI.fd`, `caihong.dtb`, `live.dtb`, `vpu33_4v.mbn`, `gen70900_*`, `caihong_nt36532_csot.bin`, `hmtbtfw20.tlv`, `hmtnv20.bin`, `amss.bin`, `m3.bin`, `bdwlan.*`) | 在 `firmware/*/manifest.json` 与 `proprietary-files.txt` 中仅记录精确大小与 SHA-256 哈希；提供 `scripts/check-device-prep.py` 一键核验 |
| 原厂分区与大归档 (`board/stock-partitions/`, `board/storage-layout/`, `board/uefi-assets/`, ColorOS ROM 压缩包, Mesa 源码大压缩包) | 全部排除并在 `.gitignore` 中禁止提交 |

## 3. 跨机与干净克隆可构建性修正

1. **移除对本地冗余克隆 `upstream/UniXNU-sheng/` 的隐式依赖**：`build-opd2404-22G100-board.py` 中 `BoardClock` 头文件路径已指向本仓库自带的 `board/device/package`（已验证包含 `BoardClock.h`）。
2. **双路径固件查找 (`_find_fw`)**：`build-opd2404-22G100-board.py` 与 `pack-opd2404-22G100.py` 同时支持标准 `firmware/<group>/...` 目录与旧版 `board/...` 目录，避免路径不匹配报错。
3. **解除个人基线 `boot.img` 哈希锁死**：`rebuild-opd2404-22G100-007.py` 与 `check-opd2404-22G100-007.py` 支持 `--skip-baseline-boot-hash` / `OPD_SKIP_BASELINE_BOOT_HASH=1`，新克隆环境下使用任意 `UNIXNU_UNIQUE_CHIP_ID` 生成的基线均可顺利重建至 Build 041。
4. **统一构建与校验入口**：新增 `scripts/check-device-prep.py` 与 `scripts/build-opd2404-22G100.py`，并内置开源 MIT `arm64e` Mesa 预编译库（`metal/mesa-prebuilt/`）与 `v497-ir3-pac/`，克隆后可直接编译 Wi-Fi/AWDL、Metal 与 HAL 模块。
