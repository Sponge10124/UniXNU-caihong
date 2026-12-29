# UniXNU caihong (OPD2404 / 一加平板 Pro)

[English](README.md)

面向 **一加平板 Pro（`OPD2404` / `caihong`，高通 SM8650 / Adreno 750 / WCN7850）** 的板级开源仓库，基于 [UniXNU](https://github.com/UniXNU/UniXNU) 并参考官方 [UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng) 组织结构，目标系统为原生 **`arm64e` iPadOS 18.6.2（`22G100`，`iPad16,5` / `J720AP`）**。

> **隐私与合规说明**：本仓库已彻底清理所有个人序列号、ECID/UDID、真实 Wi-Fi/蓝牙 MAC 地址、个人设备取证日志、截图、Apple IPSW 与高通/一加专有固件二进制。详见 [docs/PRIVACY_AND_BUILD_AUDIT.md](docs/PRIVACY_AND_BUILD_AUDIT.md)。

## 硬件与功能支持状态（iPadOS 18.6.2 / `22G100`）

| 子系统 | 状态 | 说明 |
| :--- | :--- | :--- |
| CPU | ✅ 可用 | SM8650 8 核原生 `arm64e`（16 KiB 页），Edge 调度、DVFS、94 ℃ 温控保护 |
| GPU | ✅ 可用 | Adreno 750（`NativeMetal` + 内置 MIT 开源预编 `arm64e` Mesa），DCVS，GMEM 清零防黑条 |
| 内屏显示 | ✅ 可用 | 3000×2120 120 Hz，`display-rotation=270`，DPU 10.0 直出，250 Hz KTZ8866 平滑背光 |
| 视频硬解 | ✅ 可用 | `QcomIris`（SM8650 VPU33）+ VideoToolbox |
| 存储 | ✅ 可用 | 原生 UFS 4.0 根分区，64 GiB 持久化 APFS Data（`data-persist=2`） |
| 触控与键鼠 | ✅ 可用 | Novatek NT36532 SPI 触控、实体按键、磁吸 Pogo 键盘套 |
| 自动旋转与传感器 | ✅ 可用 | ADSP QMI/SEE `icm4x607` 6 轴 IMU、Report 5 + `0xff15/2` 时间戳、J522 CoreMotion `hw_type=199`、竖屏多任务模糊定向修复 |
| USB-C | ✅ 可用 | DWC3 Device（支持 `usbmuxd` / `idevicesyslog`）+ xHCI Host |
| Wi-Fi 与隔空投送 | ✅ 可用 | WCN7850（`Ath12kWifi`），软件 AWDL + 硬件数据路径 |
| 蓝牙 | ✅ 可用 | WCN7850 UART H4（`QcaBluetooth` iOS 18 适配） |
| 音频与麦克风 | ✅ 可用 | 6 扬声器 + WCD939x SoundWire TX 双麦阵列，`ShengAudio.driver` HAL（AID 2022、独立录音时间轴、`kMicSource` 与 `scci` 4 字节读取修复） |
| 壁纸 / PosterBoard | ✅ 可用 | VFS >255B 路径压缩、Class D xattr 模拟、单编译线程防 225 MiB Jetsam、持久化 MSL 缓存、横屏预览配对 |
| 第三方应用侧载 | ✅ 可用 | `UniXNUAppSync` 22G100（修复 `installd` Seatbelt `flock`/`chown` 拒绝） |
| 电池与遥测 | ✅ 可用 | 双电量计电量显示与充电功率遥测 |
| 摄像头 | ⛔ 未接入 | 内核驱动仅编译校验，尚未接入 `cameracaptured` |

---

## 一、编译主机环境准备（macOS）

推荐使用 **Apple Silicon Mac**（已安装 Xcode 及 iOS Platform SDK）：

```bash
# 1. 安装 Xcode 与命令行工具
xcode-select --install
sudo xcode-select -s /Applications/Xcode.app/Contents/Developer

# 2. 安装 Homebrew 工具依赖
brew install llvm mtools dtc android-platform-tools libimobiledevice

# 3. 安装 Rust nightly 与 rust-src（编译 arm64e NativeMetal 必需）
curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh
rustup toolchain install nightly
rustup component add rust-src --toolchain nightly

# 4. 一键环境体检
./env-check.sh
```

---

## 二、设备端与专有输入准备

参照官方 `UniXNU-sheng` 规范，以下专有文件需由用户从**自己的设备或 Apple 官方渠道**准备，不随 Git 仓库分发：

1. **Apple 官方 IPSW**：下载 `iPad_Pro_M4_18.6.2_22G100_Restore.ipsw` 并放入：
   ```text
   ipsw/iPad_Pro_M4_18.6.2_22G100_Restore.ipsw
   ```
2. **OPD2404 专有固件**：从自己的 ColorOS 14.1 平板提取，按 [firmware/README.md](firmware/README.md) 与 [proprietary-files.txt](proprietary-files.txt) 放到 `firmware/` 对应目录：
   - `firmware/uefi/{SILICIUM_UEFI.fd,caihong.dtb}`
   - `firmware/pad-info/{live.dtb,vpu33_4v.mbn}`
   - `firmware/adreno/{gen70900_aqe.fw,gen70900_sqe.fw,gen70900_zap.mbn,gmu_gen70900.bin}`
   - `firmware/novatek/caihong_nt36532_csot.bin`
   - `firmware/bluetooth/{hmtbtfw20.tlv,hmtnv20.bin}`
   - `firmware/wcn7850/{amss.bin,m3.bin,regdb.bin,bdwlan.elf}`
3. **可选设备标识环境变量**（不设置时自动使用安全的默认 Seed 与本地管理 MAC，与官方 `UniXNU-sheng` 一致）：
   ```bash
   export UNIXNU_UNIQUE_CHIP_ID="00000001"   # 8 或 16 位十六进制 Seed（生成 IOPlatformUUID 与 AKS 身份）
   export OPD_SERIAL_NUMBER="OPD240400001"   # 可选自定义序列号
   # 可选自定义 12 位十六进制 MAC；留空则由 UNIXNU_UNIQUE_CHIP_ID 确定性派生 02:xx:xx:xx:xx:xx 本地管理地址
   # export OPD_WIFI_MAC="020000000001"
   # export OPD_BT_MAC="020000000002"
   ```
4. **一键校验所有准备好的文件与 SHA-256**：
   ```bash
   python3 scripts/check-device-prep.py
   ```

---

## 三、克隆后直接构建

### 1. 独立子模块构建（无需先准备 IPSW 即可验证）

```bash
# 编译 WCN7850 Wi-Fi + 软件 AWDL 静态库 (nw_mainline_awdl.a)
python3 scripts/build-opd2404-22G100.py --stage awdl

# 编译 Adreno 750 Metal 驱动 (NativeAdrenoMetal.bundle，直接复用开源预编 arm64e Mesa)
python3 scripts/build-opd2404-22G100.py --stage metal

# 编译 CoreAudio HAL 音频/麦克风插件 (ShengAudio.driver，含全部 22G100 补丁)
python3 scripts/build-opd2404-22G100.py --stage hal
```

### 2. 完整系统与最新 Build 041 `boot.img` 构建（完成设备端与 IPSW 准备后）

```bash
# 1) 首次安装需要：从官方 IPSW 构建 userdata 根镜像
python3 scripts/build-opd2404-22G100.py --stage userdata

# 2) 构建基础 XNU 内核树与 release-22G100 基线产物
python3 scripts/build-opd2404-22G100.py --stage xnu-base

# 3) 构建 AppSync 22G100 侧载组件
python3 scripts/build-opd2404-22G100.py --stage appsync

# 4) 构建最终 Build 041 boot.img 并自动执行主机离线回归检查
#    请将 COUNTER,UTC 替换为你本机实测的 PMIC 计数器与当前 UTC 秒数
python3 scripts/build-opd2404-22G100.py --stage rebuild --build 041 --rtc-anchor COUNTER,UTC
```

可以先用 `--dry-run` 预览完整构建命令：

```bash
python3 scripts/build-opd2404-22G100.py --stage all --rtc-anchor 10000,1798400000 --dry-run
```

---

## 四、安全启动与刷入

```bash
# 仅首次安装时刷入根镜像（注意：会覆盖目标 userdata/双系统分区！）
# fastboot flash userdata build/release-22G100/userdata-root-22G100.simg
# fastboot reboot bootloader

# 强烈推荐：使用 RAM 临时启动测试（绝不覆盖 Android boot 分区）
fastboot boot build/rebuild-041-*/boot.img
```

> **安全提醒**：新镜像务必优先使用 `fastboot boot` 临时验证；除刻意重置 iPadOS 数据外，不要传 `data-reset=1`。

## 许可证

遵循 [BSD-2-Clause-Patent](LICENSE) 许可证（与上游 [UniXNU](https://github.com/UniXNU/UniXNU) 一致）。
