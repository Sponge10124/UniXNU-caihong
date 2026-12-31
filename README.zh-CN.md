# UniXNU caihong (OPD2404 / 一加平板 Pro) — iPadOS 27.0.1 (`24A446`)

[English](README.md)

面向 **一加平板 Pro（`OPD2404` / `caihong`，高通 SM8650 / Adreno 750 / WCN7850）** 的板级开源仓库，基于 [UniXNU](https://github.com/UniXNU/UniXNU) 并参考官方 [UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng) 与 `ipados-18.6.2` 分支结构，目标系统为原生 **`arm64e` iPadOS 27.0.1（`24A446`，`iPad17,3` / `J820AP`）R5 整合版**。

> **隐私与合规说明**：本仓库已彻底清理所有个人序列号、ECID/UDID、真实 Wi-Fi/蓝牙 MAC 地址、个人设备取证日志、截图、Apple IPSW 与高通/一加专有固件二进制。详见 [docs/PRIVACY_AND_BUILD_AUDIT.md](docs/PRIVACY_AND_BUILD_AUDIT.md)。
>
> **完整从零构建与双系统指南**（含克隆后逐步命令、固件提取、保留安卓 `unixnu` 双系统分区、12.952 GiB 大内存与 Windows 用户方案）：见 [docs/BUILD_GUIDE.zh-CN.md](docs/BUILD_GUIDE.zh-CN.md)。

## 硬件与功能支持状态（iPadOS 27.0.1 / `24A446` R5）

| 子系统 | 状态 | 说明 |
| :--- | :--- | :--- |
| CPU 与内存 | ✅ 可用 | SM8650 8 核原生 16 KiB `arm64e`（`xnu-12377.121.6`），Edge 调度、DVFS；默认通用 **4.75 GiB** 内存，16 GB 机型配合 R5 UEFI 可开启 L1[0] 物理映射重定位的 **12.952 GiB** 大内存窗口 |
| GPU（Metal / GLES） | ✅ 可用 | Adreno 750（`NativeMetal` + 内置 MIT 开源预编 `arm64e` Mesa），R5 `simple-sysmem` 线性通道、QuartzCore 三缓冲节拍、`IOGLESMetalBundleName=AppleMetalGLRenderer` |
| 内屏显示 | ✅ 可用 | 3000×2120 120 Hz，`display-rotation=270`，DPU 10.0 直出，KTZ8866 背光 |
| 存储与双系统 | ✅ 可用 | 原生 UFS 4.0 根分区，支持 **`unixnu` 优先 GPT 查找**（可保留安卓 `userdata` 并存双系统，也可单系统刷入 `userdata`），64 GiB 持久化 APFS Data（`data-persist=2 data-fua=1`） |
| 触控与键鼠 | ✅ 可用 | Novatek NT36532 SPI 多点触控、实体按键、磁吸 Pogo 键盘套 |
| 自动旋转与传感器 | ✅ 可用 | ADSP QMI/SEE 6 轴 IMU + 磁力计/指南针（`/product/compass`），J522 CoreMotion 身份（`product-id`） |
| USB-C | ✅ 可用 | DWC3 Device（支持 `usbmuxd` / `idevicesyslog`）+ xHCI Host |
| Wi-Fi 与隔空投送 | ✅ 可用 | WCN7850（`Ath12kWifi` + `unixnu-wpa_supplicant`），软件 AWDL + 硬件数据路径 |
| 蓝牙 | ✅ 可用 | WCN7850 UART H4（`QcaBluetooth` iOS 27 适配：`BlueTool`、`bluetoothd`、`QcaBTType0.dylib`） |
| 音频与麦克风 | ✅ 可用 | 扬声器 + 4 声道逻辑 / 2 声道物理麦图，`ShengAudio.driver` HAL（`AID2029`、线性/反 dB 音量控制、采集安全偏移） |
| 壁纸与 Safari 设置 | ✅ 可用 | 6 套 PNG/CAML 官方壁纸覆盖层（`iPadOS_17` + `Lake` × 2 尺寸）、照片壁纸 HEIF 回退、完整 983 文件 `MobileSafariSettings.bundle` |
| 侧载与界面适配 | ✅ 可用 | `UniXNUAppSync` 24A446（`AppSync.m` + `Signing.m` + R5 `Viewport.m` + `Spotlight.m`）、`libunixnu-ldid.dylib`、`FairPlayIOKit` + `NativeAES` |
| 视频硬解 | ⚠️ 实验性 | `QcomIris`（SM8650 VPU33）+ `VtParavirt` 已完整编入内核，R5 默认 `opd2404-iris33=0 vt-paravirt=0` 以保证稳定性 |
| 电池与遥测 | ✅ 可用 | PMIC GLINK 电量上报（`ShengBattery`）；原厂 67 W SuperVOOC 私有快充协议未接入 |
| 摄像头 | ⛔ 未接入 | 驱动未接入 `cameracaptured` |

---

## 一、编译主机环境准备（macOS）

推荐使用 **Apple Silicon Mac**（已安装完整版 Xcode 及 iOS Platform SDK，建议预留 60 GB 以上可用空间）：

```bash
xcode-select --install
sudo xcode-select -s /Applications/Xcode.app/Contents/Developer
brew install llvm mtools dtc sevenzip blacktop/tap/ipsw android-platform-tools libimobiledevice

curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh
rustup toolchain install nightly
rustup component add rust-src --toolchain nightly

./env-check.sh
```

---

## 二、设备端与专有输入准备

参照官方 `UniXNU-sheng` 规范，以下专有文件需由用户从**自己的设备或 Apple 官方渠道**准备，不随 Git 源码分发：

1. **Apple 官方 IPSW**：下载 `iPad17,1,iPad17,2,iPad17,3,iPad17,4_27.0.1_24A446_Restore.ipsw`（官方下载链接见 [ipsw/README.txt](ipsw/README.txt)），放入：
   ```text
   ipsw/iPad17,1,iPad17,2,iPad17,3,iPad17,4_27.0.1_24A446_Restore.ipsw
   ```
2. **预编 UEFI 与 OPD2404 专有固件**（必选 15 个文件与 `ipados-18.6.2` 分支完全一致，详见 [firmware/README.md](firmware/README.md) 与 [proprietary-files.txt](proprietary-files.txt)）：
   - `firmware/uefi/{SILICIUM_UEFI.fd,caihong.dtb}`（必选，通用 4.75 GiB UEFI 与原厂 DTB）
   - `firmware/uefi/SILICIUM_UEFI_R5_13G.fd`（*可选*，16 GB 内存机型开启 12.952 GiB 大内存；补丁源码见 [board/uefi/r5-13g/](board/uefi/r5-13g/)）
   - `firmware/pad-info/{live.dtb,vpu33_4v.mbn}`
   - `firmware/adreno/{gen70900_aqe.fw,gen70900_sqe.fw,gen70900_zap.mbn,gmu_gen70900.bin}`
   - `firmware/novatek/caihong_nt36532_csot.bin`
   - `firmware/bluetooth/{hmtbtfw20.tlv,hmtnv20.bin}`
   - `firmware/wcn7850/{amss.bin,m3.bin,regdb.bin,bdwlan.elf}`
3. **可选设备标识环境变量**（不设时自动使用安全默认 Seed 与本地管理 MAC）：
   ```bash
   export UNIXNU_UNIQUE_CHIP_ID="00000001"   # 8 或 16 位十六进制 Seed（生成 IOPlatformUUID 与 AKS 身份）
   export OPD_SERIAL_NUMBER="OPD240400001"   # 可选自定义序列号
   # 可选自定义 12 位十六进制 MAC；留空则由 UNIXNU_UNIQUE_CHIP_ID 确定性派生 02:xx:xx:xx:xx:xx 本地管理地址
   # export OPD_WIFI_MAC="020000000001"
   # export OPD_BT_MAC="020000000002"
   ```
4. **一键校验环境与全部准备好的文件（含 SHA-256）**：
   ```bash
   python3 scripts/build-opd2404-24A446.py --stage check
   ```

---

## 三、克隆后按顺序直接构建

> **注意顺序**：必须先跑 `--stage ipsw` 和 `--stage awdl`，再跑 `--stage xnu-base`。

### 1. 独立子模块构建（克隆后即可直接编，无需 IPSW）

```bash
# 编译 WCN7850 Wi-Fi + 软件 AWDL 静态库 (nw_mainline_awdl.a)
python3 scripts/build-opd2404-24A446.py --stage awdl

# 编译 Adreno 750 Metal 驱动 (NativeAdrenoMetal.bundle，含 R5 simple-sysmem 与 SettingsScope.m)
python3 scripts/build-opd2404-24A446.py --stage metal

# 编译 CoreAudio HAL 音频/麦克风插件 (ShengAudio.driver，含 R5 AID2029 4 麦/立体声图)
python3 scripts/build-opd2404-24A446.py --stage hal
```

### 2. 完整系统与 R5 `boot.img` 构建（放好 IPSW 与 `firmware/` 后）

```bash
# 1) 从官方 IPSW 解出并校验 kernelcache.decompressed、DeviceTree、trustcache 与 App/OS/SystemOS DMG
python3 scripts/build-opd2404-24A446.py --stage ipsw

# 2) 首次安装需要：构建带 OS.vroot/SystemOS.vroot 校验表的根镜像
python3 scripts/build-opd2404-24A446.py --stage userdata
# 若使用保留安卓的 `unixnu` 独立双系统分区，传入 `fastboot getvar partition-size:unixnu` 的精确字节数：
# python3 scripts/build-opd2404-24A446.py --stage userdata --unixnu-size 0x1a00000000

# 3) 配置并构建 XNU 12377.121.6 + 全套 89 个 OPD2404 R5 板级驱动 + 64 GiB Data 种子
python3 scripts/build-opd2404-24A446.py --stage xnu-base

# 4) 编译 10 个 R5 XNU 源码覆盖件 + 16 个 -Oz XNU 对象，重链并预链 FairPlayIOKit + AppleHIDALSService
python3 scripts/build-opd2404-24A446.py --stage kernel

# 5) 构建 AppSync 24A446 与 R5 SpringBoard 界面适配 (Viewport.m + Spotlight.m)
python3 scripts/build-opd2404-24A446.py --stage appsync

# 6) 从用户 IPSW/源码构建 R5 用户态资源（6 套 PNG 壁纸、983 文件 Safari 设置、launchd 日志、QcaBluetooth、wpa_supplicant）
python3 scripts/build-opd2404-24A446.py --stage extras

# 7) 打包 NGPUADD2 gpuaddon.bin、trustcache.bundle、自定义设备树 ADT、FAT ESP 与最终 boot.img
#    （首次初始化 Data 分区时可附加 `--data-reset 2` 以初始化 64 GiB Data 并进入 Hello 激活界面）
python3 scripts/build-opd2404-24A446.py --stage pack
```

也可以先用 `--dry-run` 预览全部 11 个阶段的执行命令：

```bash
python3 scripts/build-opd2404-24A446.py --stage all --dry-run
```

---

> **硬件 SKU 与双系统说明**：
> - 本分支 `RootLayout.h` 优先查找 GPT 中的 **`unixnu`** 分区，未找到时才回退到 `userdata`——可无缝实现“保留安卓 + iPadOS 独立分区双系统”（`unixnu` 分区最小约 81 GiB，推荐 96–128 GiB）。
> - `board/device/board.toml` 默认 `[userdata]` LBA（`3769068..123786234`，约 457.83 GiB）与 `caihong.dtb` 来自 **512 GB / 16 GB** 参照机。128 GB / 256 GB 机型请先按本机 GPT 调整 `[userdata]` LBA；8 GB / 12 GB 内存机型请使用通用 4.75 GiB 配置（`SILICIUM_UEFI.fd`）并替换本机对应的 `caihong.dtb`。

## 四、安全启动与刷入

```bash
# 首次安装方案 A（推荐）：刷入独立 `unixnu` 双系统分区（保留 Android 数据！）
# fastboot flash unixnu build/release-24A446/unixnu-root-24A446.simg
# fastboot reboot bootloader

# 首次安装方案 B：单系统刷入 `userdata`（注意：会清空 Android userdata 分区！）
# fastboot flash userdata build/release-24A446/userdata-root-24A446.simg
# fastboot reboot bootloader

# 强烈推荐：始终使用 RAM 临时启动测试（绝不覆盖 Android boot 分区）
fastboot boot build/release-24A446/boot.img
```

> **安全提醒**：新镜像务必优先使用 `fastboot boot` 临时验证；首次安装时在 DarwinBoot 菜单选择 **Install and boot → Erase Data, show Hello, boot**（或用 `--data-reset 2` 打首启镜像），日常启动切勿附加 `data-reset`。

## 许可证

遵循 [BSD-2-Clause-Patent](LICENSE) 许可证（与上游 [UniXNU](https://github.com/UniXNU/UniXNU) 一致）。
