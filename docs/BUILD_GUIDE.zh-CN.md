# 从零克隆到构建与启动指南（OPD2404 / iPadOS 18.6.2 `22G100`）

本指南面向首次从 GitHub 克隆 `UniXNU-caihong` 的用户，说明如何从零完成**主机环境安装 → 固件与 IPSW 准备 → 按顺序完整构建 → 安全启动到一加平板 Pro（`OPD2404` / `caihong`）**。

---

## 0. 开始前须知

- **编译主机**：Apple Silicon Mac（macOS），已安装完整版 Xcode（含 iOS Platform SDK），建议预留 **50 GB 以上**可用磁盘空间。
- **目标设备**：一加平板 Pro（`OPD2404` / SM8650），已解锁 Bootloader；**未熔断（ARB=0 / ColorOS 14.1）与一次熔断（ARB=1 / ColorOS 15+）设备均可使用**。
- **熔断（ARB）安全说明（未熔断用户必读）**：
  - ✅ 本指南中的 `fastboot boot`、`ufswake.efi`（非安全态 UFS 唤醒）与 `fastboot flash userdata`（或双系统 `unixnu`）**均不会改变设备熔断状态**。
  - ⛔ **未熔断设备严禁**刷入 ColorOS 15+ 全量包/OTA/9008 救砖包或任何高版本 `xbl`/`abl`/`tz`/`boot`/`vendor_boot`/`init_boot`/`vbmeta` 分区——请只从平板当前已有系统只读提取固件，切勿升级底包。详见 [`ARB_COMPAT_AND_FUSE_SAFETY.zh-CN.md`](ARB_COMPAT_AND_FUSE_SAFETY.zh-CN.md)。
- **硬件规格与分区差异（务必先看）**：
  - 仓库默认配置对应 **512 GB 存储 / 16 GB 内存** 参照机：
    - `board/device/board.toml` 中 `[userdata]` 默认 `first_lba = 3769068`、`last_lba = 123786234`（约 457.83 GiB）。
    - GitHub Release `uefi-v426` 中的 `caihong.dtb` 对应 16 GB 内存。
  - **128 GB / 256 GB 或双系统用户**：在执行 `--stage userdata` 之前，必须按自己平板实际 GPT 分区起止 LBA 修改 `board/device/board.toml` 的 `[userdata]`。
  - **8 GB / 12 GB 内存用户**：`board.toml` 里的 `dram_size = "0x80000000"`、`owned_memory_size = "0x130000000"` 保持兼容，但请将 `firmware/uefi/caihong.dtb` 替换为你对应内存版本的 DTB。

---

## 1. 克隆仓库

```bash
git clone -b ipados-18.6.2 https://github.com/sponge10124/UniXNU-caihong.git
cd UniXNU-caihong
```

---

## 2. 安装编译依赖并检查 Mac 环境

1. 安装 Xcode（App Store）并在 Xcode → Settings → Components 中确保已下载 **iOS Platform SDK**。
2. 安装命令行工具、Homebrew 依赖与 Rust nightly 工具链：

```bash
xcode-select --install
sudo xcode-select -s /Applications/Xcode.app/Contents/Developer

brew install llvm mtools dtc android-platform-tools libimobiledevice

curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh
source "$HOME/.cargo/env"
rustup toolchain install nightly
rustup component add rust-src --toolchain nightly
```

3. 运行环境检查脚本，确认核心工具全部为 `[OK]`：

```bash
./env-check.sh
```

---

## 3. 准备 Apple IPSW 与 15 个设备专有固件

仓库不分发任何 Apple / 高通 / 一加专有二进制，需自行放到对应路径：

### 3.1 Apple 官方 IPSW

下载官方 **iPad Pro M4 13" iPadOS 18.6.2 (`22G100`)** 固件并放入：

```text
ipsw/iPad_Pro_M4_18.6.2_22G100_Restore.ipsw
```

### 3.2 预编 UEFI 与设备固件（共 15 个文件）

1. **UEFI 与 DTB**（可直接从本仓库 GitHub Releases 下载 `uefi-v426` / `OPD2404-UEFI-v426.zip` 解压）：
   - `firmware/uefi/SILICIUM_UEFI.fd`
   - `firmware/uefi/caihong.dtb`（8/12 GB 内存版请替换为本机对应 DTB）
2. **从自己的 OPD2404（ColorOS 14.1）提取其余 13 个文件**：

| 本地放置路径 | 对应文件 | 设备 / 官方包常见来源 |
| :--- | :--- | :--- |
| `firmware/pad-info/` | `live.dtb` | 运行中的平板 `/sys/firmware/fdt` |
| `firmware/pad-info/` | `vpu33_4v.mbn` | `/vendor/firmware/vpu33_4v.mbn` |
| `firmware/adreno/` | `gen70900_aqe.fw`, `gen70900_sqe.fw`, `gen70900_zap.mbn`, `gmu_gen70900.bin` | `/vendor/firmware/` |
| `firmware/novatek/` | `caihong_nt36532_csot.bin` | `/vendor/firmware/` |
| `firmware/bluetooth/` | `hmtbtfw20.tlv`, `hmtnv20.bin` | `/vendor/bt_firmware/image/` |
| `firmware/wcn7850/` | `amss.bin`, `m3.bin`, `regdb.bin`, `bdwlan.elf` | `/vendor/firmware_mnt/image/kiwi/` 或 `/odm/firmware/` |

> 每个 `firmware/*/` 目录下都有 `manifest.json`，记录了参考 ColorOS 14.1 的文件大小与 SHA-256。

### 3.3 可选：自定义设备标识（不设则自动用安全默认值）

```bash
export UNIXNU_UNIQUE_CHIP_ID="00000001"
export OPD_SERIAL_NUMBER="OPD240400001"
# 如需指定本地管理 MAC（12 位十六进制），可取消注释：
# export OPD_WIFI_MAC="020000000001"
# export OPD_BT_MAC="020000000002"
```

### 3.4 一键校验输入文件

```bash
python3 scripts/build-opd2404-22G100.py --stage check
```

如需严格校验所有 15 个固件的 SHA-256 与参考值完全一致，可加 `--strict-hash`：

```bash
python3 scripts/build-opd2404-22G100.py --stage check --strict-hash
```

看到 `PASS: All required device firmware and IPSW inputs are ready!` 即可进入构建。

---

## 4. 按顺序执行完整构建

> **必须遵守依赖顺序**：`ipsw` 和 `awdl` 必须在 `xnu-base` 之前执行；`metal`、`hal`、`xnu-base`、`appsync` 必须在 `baseline` 之前执行。首次跑 `xnu-base` 时需要联网拉取稀疏 `mu_basecore` 仓库以自动编译 `TianoCompress`。

可以先运行一次 `--dry-run` 预览完整命令队列：

```bash
python3 scripts/build-opd2404-22G100.py --stage all --rtc-anchor "10000,$(date +%s)" --dry-run
```

确认无误后，按下面 **9 个步骤**依次执行（每一步都可以单独重跑）：

```bash
# 1) 解包 IPSW：提取 kernelcache.decompressed、DeviceTree.j720ap.raw、trustcache 与 8 GB OS DMG
python3 scripts/build-opd2404-22G100.py --stage ipsw

# 2) 编译 WCN7850 Wi-Fi + 软件 AWDL 静态库 (nw_mainline_awdl.a)
python3 scripts/build-opd2404-22G100.py --stage awdl

# 3) 编译并签名 Adreno 750 Metal 驱动 (NativeAdrenoMetal.bundle，复用仓库内置 MIT arm64e Mesa)
python3 scripts/build-opd2404-22G100.py --stage metal

# 4) 编译并签名 CoreAudio HAL 音频/双麦驱动 (ShengAudio.driver，含 22G100 全套补丁)
python3 scripts/build-opd2404-22G100.py --stage hal

# 5) 首次安装构建 userdata 根镜像 (userdata-root.simg；非 512 GB 机型请先改 board.toml [userdata])
python3 scripts/build-opd2404-22G100.py --stage userdata

# 6) 配置 defconfig、编译 TianoCompress、构建 XNU 11417 + OPD2404 22G100 内核与基础运行环境
python3 scripts/build-opd2404-22G100.py --stage xnu-base

# 7) 编译 AppSync 22G100 侧载组件
python3 scripts/build-opd2404-22G100.py --stage appsync

# 8) 从零组装 build/release-22G100/ 基线与 NGPUADD2 gpuaddon.bin
python3 scripts/build-opd2404-22G100.py --stage baseline

# 9) 生成最终 Build 041 boot.img 并自动执行离线回归检查
python3 scripts/build-opd2404-22G100.py --stage rebuild --build 041 --rtc-anchor "10000,$(date +%s)"

# 10)（推荐：未熔断 ARB=0 与一次熔断 ARB=1 通用）注入 ufswake.efi 并生成 header_version=2 启动镜像
#     - 如设备为 manifest v1 userdata / 双系统 unixnu，额外追加 `--simg /path/to/userdata-root.simg --full-vroot`
python3 scripts/build-opd2404-22G100.py --stage arb-boot --build 041 --dtb firmware/pad-info/live.dtb --with-reset
```

### 关于两个常见参数/细节的说明

1. **`--rtc-anchor COUNTER,UTC` 怎么填**：
   - 首次还没有上机实测过 PMIC 计数器时，直接用 `"10000,$(date +%s)"` 即可正常编出可启动的 `boot.img`。
   - 进系统后若希望每次开机时间精准对齐，从串口/内核日志记录本机当时的 PMIC 计数器值 `COUNTER` 和对应 Unix 秒数 `UTC`，重跑第 9 步即可。
2. **蓝牙用户态 `bluetoothd`（可选）**：
   - `--stage baseline` 自动打包 `NativeAdrenoMetal.bundle`、`NativeAdrenoMetal.publish`、`ShengAudio.driver`、WCN7850 Wi-Fi 固件与 Adreno/Iris 固件。
   - 如需完整蓝牙功能，可从解密后的 22G100 系统盘提取 `bluetoothd`，使用仓库自带的 `upstream/QcaBluetooth/tools/native_ios18.py` 打补丁并并入 `gpuaddon`。

---

## 5. 产物位置与上机启动

构建完成后，主要产物位于：

- **首次安装根镜像**：`build/unixnu-out/caihong/ipados-18.6.2-22G100/opd2404_ipados18/userdata/userdata-root.simg`
- **最终可启动镜像**：`build/rebuild-041-<id>/boot.img`

### 5.1 首次安装（会清空目标 `userdata` 分区，请先备份安卓数据！）

平板进入 Fastboot 模式后执行：

```bash
fastboot flash userdata build/unixnu-out/caihong/ipados-18.6.2-22G100/opd2404_ipados18/userdata/userdata-root.simg
fastboot reboot bootloader
```

### 5.2 启动 iPadOS（推荐始终使用 `fastboot boot`，不改熔断状态）

```bash
# 未熔断（ARB=0）与一次熔断（ARB=1）通用镜像：
fastboot boot build/arb-boot-041/boot-ufswake-vroot-v2.img
# 若仅在未熔断 ColorOS 14.1 设备上测试主线 v0 镜像，也可用：
# fastboot boot build/rebuild-041-*/boot.img
```

> **安全红线**：
> - **不要**使用 `fastboot flash boot`（或刷写 `abl`/`xbl`/`tz`/`vendor_boot`/`init_boot`/`vbmeta`），始终用 `fastboot boot` 从 RAM 临时启动，既不破坏原厂 Android，也**绝不会改变熔断状态**。
> - 日常更新新编的 `boot.img` 时，**不要**给内核传 `data-reset=1`，否则会清空 64 GiB 持久化 APFS Data 分区（仅当 Data 卷损坏出现 `errno 92` 时临时使用一次 `boot-resetdata-v2.img`）。

---

## 6. Windows 用户如何编译与上机？

**Windows 原生环境与 WSL2 均无法直接完整编译本项目，编译阶段必须使用 macOS。**

### 为什么不能在 Windows / WSL2 上直接编？

- **Apple Xcode 与 `iPhoneOS.sdk` 硬依赖**：`xnu-base`、`awdl`、`metal`、`hal`、`appsync` 全程依赖 Apple `xcrun`、支持 `arm64e` + `-mkernel` 的 Apple Clang、`lipo`、`codesign` 以及 iOS Platform SDK。
- **macOS `hdiutil` 硬依赖**：挂载 Apple OS DMG、生成 `--init-data` 持久化 Data 种子镜像直接调用 macOS 原生 `hdiutil`。

### Windows 用户的 3 种可行做法

1. **云端 Mac 编译 + Windows 刷机（推荐，最省事）**
   - 临时租用按小时计费的 Apple Silicon 云 Mac（建议预留 80 GB 磁盘），按本指南第 1–4 节跑完全套构建（约 30–60 分钟）。
   - 将生成的 `userdata-root.simg` 与 `boot.img` 下载回 Windows。
2. **GitHub Actions `macos-15` 云构建（需私有仓库）**
   - Fork 为**私有仓库**（切勿将高通/一加专有固件或 Apple IPSW 上传到公开仓库），使用 Apple Silicon Runner（`macos-15`，自带 Xcode）拉取自己托管在私有存储中的固件与 IPSW 执行构建；注意及时清理中间文件以防 runner 磁盘空间不足。
3. **本地 macOS 虚拟机（零费用，但编译较慢）**
   - 在 Windows（VMware）或 Linux（KVM）中安装 macOS 虚拟机并配置完整版 Xcode + iOS Platform SDK（建议至少 **16 GB 内存 + 100 GB 磁盘**）。目标架构 `arm64e` 为交叉编译，x86_64 macOS 虚拟机也能编出产物，但全量耗时会明显长于真机 Apple Silicon Mac（约 1–2 小时）。

### Windows 端刷入与启动（无需 Mac）

拿到 macOS 编出的 `userdata-root.simg` 与 `boot.img` 后，在 Windows 安装 [Android Platform Tools](https://developer.android.com/tools/releases/platform-tools) 与高通/一加 Fastboot 驱动，即可在 PowerShell / CMD 直接刷入与启动：

```powershell
# 仅首次安装执行（会清空目标 userdata 分区，请先备份安卓数据！）
fastboot flash userdata userdata-root.simg
fastboot reboot bootloader

# 始终使用 RAM 临时启动（不要执行 fastboot flash boot）
fastboot boot boot.img
```

---

## 7. 常见问题速查

| 现象 | 排查与解决 |
| :--- | :--- |
| `./env-check.sh` 报 `iphoneos SDK` 缺失 | 打开 Xcode → Settings → Components 安装 iOS Platform SDK，并执行 `sudo xcode-select -s /Applications/Xcode.app/Contents/Developer` |
| `--stage metal` 报 Rust `build-std` / `rust-src` 失败 | 执行 `rustup toolchain install nightly && rustup component add rust-src --toolchain nightly` |
| `--stage check` 报固件 `[WARN]`（SHA-256 不同） | 说明设备 ColorOS 小版本不同；若确认来源正确，不加 `--strict-hash` 可继续，但如遇到触控/Wi-Fi/显示异常请优先对齐 ColorOS 14.1 |
| `--stage xnu-base` 报找不到 `nw_mainline_awdl.a` 或 `kernelcache.decompressed` | 顺序跑反了，先跑完 `--stage ipsw` 和 `--stage awdl` 再跑 `--stage xnu-base` |
| `--stage xnu-base` 卡在 `TianoCompress` | 该步骤首次会从 GitHub 拉取 `mu_basecore` 稀疏源码并编译，请确保终端能访问 GitHub |
| 非 512 GB / 非 16 GB 机型刷 `userdata` 失败或开机异常 | 检查是否已按本机 GPT 修改 `board/device/board.toml [userdata]` 起止 LBA，以及 8/12 GB 机型是否替换了对应 `caihong.dtb` |
