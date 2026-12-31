# 隐私清理、专有文件剥离与可构建性审计报告（iPadOS 27.0.1 / `24A446` R5）

本报告记录将本地 `iPadOS27.0` 开发工作区（最新 R5 实机验证基线）整理为可公开上传 GitHub 的 `ipados-27.0.1` 仓库时执行的所有隐私脱敏、专有二进制剥离与干净克隆可构建性改造。

## 1. 已彻底移除的隐私与个人资产

| 类别 | 处理方式 |
| :--- | :--- |
| 本机用户绝对路径 | 全部改写为基于 `Path(__file__).resolve()` 的相对路径；彻底排除 `Output/`、`Private/`、`Releases/`、`build/`、`.cache/` 与历史构建目录 |
| 个人设备序列号与调试串口/ADB ID | 排除所有本地设备配置与 `Tuning/R5/OPD2404.toml`；`board.toml` 与 `pack-opd2404-24A446.py` 使用占位符 `OPD240400001`（支持 `OPD_SERIAL_NUMBER` 环境变量） |
| 个人 ECID / UDID (`chip-id`) | 彻底移除个人 `chip-id`；打包脚本改为读取 `UNIXNU_UNIQUE_CHIP_ID`（默认 `00000001`，与官方 `UniXNU-sheng` 一致） |
| 个人真实 Wi-Fi / 蓝牙 MAC 地址 | 彻底移除 `OPD2404.toml` 中硬编码的真实设备 MAC；改为通过 `OPD_WIFI_MAC` / `OPD_BT_MAC` 传入，或由 `UNIXNU_UNIQUE_CHIP_ID` 确定性派生 `02:xx:xx:xx:xx:xx` 本地管理地址 |
| 个人截图、实机日志与会话报告 | 排除所有 `.png` / `.jpg` / `.heic` 截图、`live-*` 日志报告与调试导出文件 |

## 2. 已剥离的专有固件与官方镜像（参照 `UniXNU-sheng` 与 `ipados-18.6.2`）

| 剥离项 | 替代方案 |
| :--- | :--- |
| Apple IPSW (`*.ipsw`, `*.dmg`, `*.aea`, `*.im4p`, `kernelcache`) | 保留 `ipsw/README.txt` 说明官方 `24A446` IPSW 下载链接与校验哈希，构建脚本按阶段自动解包并校验 |
| Qualcomm / OnePlus 专有固件（15 个必选文件 + 1 个可选 `SILICIUM_UEFI_R5_13G.fd`） | 在 `firmware/*/manifest.json` 与 `proprietary-files.txt` 中仅记录精确大小与 SHA-256 哈希；提供 `scripts/check-device-prep.py` 一键核验 |
| 预编译非开源静态归档 (`libCaihongWlanBoard.arm64e.a`) 与预编译着色器 (`cai_turn.metallib`) | `libCaihongWlanBoard.arm64e.a` 替换为 10 行开源 C++ 实现 `drivers/opd2404-src/support/CaihongWlanBoard.cpp`；移除未引用的 `.metallib`/`.air` 二进制 |
| 原厂分区镜像、历史基线 `boot.img` 与大归档 (`Inputs/`, `Reference/`, `Firmware/`) | 全部排除并在 `.gitignore` 中禁止提交；壁纸/Safari/launchd/Bluetooth/AppSync 均直接由用户 IPSW 现场重建，彻底解除对任何旧 `boot.img` 的依赖 |

## 3. 跨机与干净克隆可构建性改造

1. **R5 源码完全物化（零补丁链依赖）**：将 R5 最终验证后的 10 个 XNU `12377.121.6` 源码修改件、全部板级驱动（含 `unixnu`-优先 `RootLayout.h` 与 `BootWatchdogPolicy.c`）、Metal R5（`NativeAdrenoMetalV2.mm` + `emitter.cpp` + `SettingsScope.m`）、CoreAudio HAL（`ShengAudioPlugIn.c` + AID2029 `Tunings/`）、AppSync UI 扩展（`Viewport.m` + `Spotlight.m`）及 UEFI 13 GiB 补丁直接物化到干净源码树，摆脱本地开发期增量补丁脚本和历史快照哈希锁死。
2. **零私钥确定性 `userdata` / `unixnu` 校验根镜像**：`--stage userdata` 直接流式读取用户 24A446 IPSW 的 `OS` / `SystemOS` 4 KiB 块，计算确定性 `OS.vroot` / `SystemOS.vroot` 并与仓库自带的 544 字节 `manifest.header.bin[88:120]` 校验一致，再打包 `userdata-root-24A446.simg` 及可选双系统 `unixnu-root-24A446.simg`。
3. **零旧 `boot.img` 依赖的壁纸与用户态资源构建**：`build-opd2404-24A446-extras.py` 直接从用户 `043-68950-668.dmg` 提取并经 macOS `sips` 转换全部 20 张 HEIC 壁纸为 6 套 PNG/CAML 覆盖层，ZBM 解码 983 文件 Safari 设置包，重签 `r5-logs-24A446-b61589fc` `launchd.plist`，编译 `QcaBluetooth` iOS 27 用户态与 `unixnu-wpa_supplicant`。
4. **双内存档位支持**：无额外 UEFI 时默认编译通用 **4.75 GiB** 镜像（兼容 8/12/16 GB 内存）；提供 `firmware/uefi/SILICIUM_UEFI_R5_13G.fd` 后自动同时打包 16 GB 机型 **12.952 GiB** 主镜像与 4.75 GiB 回退镜像。

## 4. 干净克隆端到端验证摘要

在完全隔离的临时目录中，仅向干净副本填入 15 个专有固件与官方 `24A446` IPSW，完成了全链路构建与一致性验证：

- `./env-check.sh`：18/18 宿主机工具链检查通过。
- `scripts/build-opd2404-24A446.py --stage all --dry-run`：11 个阶段依赖拓扑与命令校验通过。
- `board/device/scripts/gen_iris_inputs.py`：成功从 DTS 生成 96 路 `CB INTIDs (129..728)`。
- `--stage hal`：`ShengAudio.driver`（`arm64e-apple-ios27.0`）编译、重签及 CDHash 校验通过。
- `--stage awdl`：`nw_mainline_awdl.a`（128 个目标文件，1,943,144 B）编译归档通过。
- `--stage metal`：`NativeAdrenoMetal.bundle`（9,726,480 B）编译、PAC 审计（`blr=0, xpaci=0`）与签名校验通过。
- `--stage appsync`：`UniXNUAppSync.dylib`（含 `Viewport.m` + `Spotlight.m`）、`libunixnu-ldid.dylib`、`unixnu-appinst` 及 `installd`/`MobileInstallationHelperService`/`SpringBoard` 补丁重签通过。
- `--stage extras`：6 套 PNG/CAML 壁纸（58 文件）、Safari 设置包（983 文件校验匹配）、`r5-logs-24A446-b61589fc`、`QcaBluetooth` iOS 27 用户态、`unixnu-wpa_supplicant` 全部通过。
- `unixnu defconfig opd2404_ipados_defconfig` & `unixnu status --json`：内核板级配置识别通过。
- `pack-opd2404-24A446.py`：`NGPUADD2` `gpuaddon.bin`（1,119 条目，66,516,328 B，低于 64 MiB 上限且余量 592,536 B）、`trustcache.bundle`（3 个官方模块 + 1 个工程模块，13 个 CDHash，89,492 B）以及 4.75 GiB / 12.952 GiB / 12.9526 GiB 三档 ADT 与实机验证 R5 基线逐节点比对 **0 语义差异**、内核启动参数 **0 差异**。
