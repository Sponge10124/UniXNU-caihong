# 从零克隆到构建与启动指南（OPD2404 / iPadOS 27.0.1 `24A446` R5）

本指南面向首次从 GitHub 克隆 `UniXNU-caihong`（`ipados-27.0.1` 分支）的用户，说明如何从零完成：**主机环境安装 → IPSW 与专有固件准备 → 按顺序完整构建 → 单系统或保留安卓双系统刷入 → 安全启动到一加平板 Pro（`OPD2404` / `caihong`）**。

---

## 0. 开始前须知

- **编译主机**：Apple Silicon Mac（macOS），已安装完整版 Xcode（含 iOS Platform SDK），建议预留 **60 GB 以上**可用磁盘空间。
- **目标设备**：一加平板 Pro（`OPD2404` / SM8650），已解锁 Bootloader；专有固件参考基线为 **ColorOS 14.1**。
- **硬件规格与内存/分区差异（务必先看）**：
  - 仓库默认 `board/device/board.toml [userdata]`（`first_lba = 3769068`、`last_lba = 123786234`，约 457.83 GiB）与参考 `caihong.dtb` 来自 **512 GB 存储 / 16 GB 内存** 参照机。
  - **128 GB / 256 GB 单系统用户**：执行 `--stage userdata` 前请先按本机 GPT 实际起止 LBA 修改 `board/device/board.toml [userdata]`。
  - **双系统（保留安卓）用户**：无需修改原厂 Android 分区，只要在 GPT 上划出独立 `unixnu` 分区（>= 81 GiB，推荐 96–128 GiB），构建时传入 `--unixnu-size` 即可；内核 `RootLayout.h` 启动时自动优先识别 `unixnu` 分区。
  - **8 GB / 12 GB 内存用户**：必须使用通用 4.75 GiB 内存配置（`firmware/uefi/SILICIUM_UEFI.fd`）并替换对应内存版本的 `firmware/uefi/caihong.dtb`；不要使用 16 GB 专用的 `SILICIUM_UEFI_R5_13G.fd`。

---

## 1. 克隆仓库

```bash
git clone -b ipados-27.0.1 https://github.com/Sponge10124/UniXNU-caihong.git
cd UniXNU-caihong
```

---

## 2. 安装编译依赖并检查 Mac 环境

1. 从 App Store 安装完整版 Xcode，并在 **Xcode → Settings → Components** 中下载 **iOS Platform SDK**。
2. 安装命令行工具、Homebrew 依赖与 Rust nightly 工具链：

```bash
xcode-select --install
sudo xcode-select -s /Applications/Xcode.app/Contents/Developer

brew install llvm mtools dtc sevenzip blacktop/tap/ipsw android-platform-tools libimobiledevice

curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh
source "$HOME/.cargo/env"
rustup toolchain install nightly
rustup component add rust-src --toolchain nightly
```

> 说明：`sevenzip`（`7zz`）用于免挂载提取壁纸/Safari/launchd/bluetoothd 资源，`ipsw`（配合 macOS 自带 `/usr/bin/aea`）用于解密 24A446 `.dmg.aea` 镜像。

3. 运行环境检查脚本，确认全部核心工具显示 `[OK]`：

```bash
./env-check.sh
```

---

## 3. 准备 Apple 24A446 IPSW 与 OPD2404 专有固件

仓库不分发任何 Apple / 高通 / 一加专有二进制，请按以下路径放置：

### 3.1 Apple 官方 IPSW

下载官方 **iPad Pro 13-inch (M5) iPadOS 27.0.1 (`24A446`)** 固件（官方链接见 [ipsw/README.txt](../ipsw/README.txt)）并放入：

```text
ipsw/iPad17,1,iPad17,2,iPad17,3,iPad17,4_27.0.1_24A446_Restore.ipsw
```

### 3.2 预编 UEFI 与设备固件（必选 15 个文件 + 可选 1 个 13G UEFI）

这 15 个必选固件与 `ipados-18.6.2` 分支完全一致（可直接复用）：

| 本地放置路径 | 对应文件 | 必选？ | 常见来源 |
| :--- | :--- | :--- | :--- |
| `firmware/uefi/` | `SILICIUM_UEFI.fd`, `caihong.dtb` | **必选** | 仓库 Release `uefi-v426` / 自行编译 Mu-Silicium UEFI；8/12 GB 内存版需替换为本机 DTB |
| `firmware/uefi/` | `SILICIUM_UEFI_R5_13G.fd` | *可选（仅 16 GB 机型）* | 开启 12.952 GiB 大内存窗口；源码补丁见 [board/uefi/r5-13g/](../board/uefi/r5-13g/) |
| `firmware/pad-info/` | `live.dtb`, `vpu33_4v.mbn` | **必选** | 运行中的平板 `/sys/firmware/fdt`；`/vendor/firmware/vpu33_4v.mbn` |
| `firmware/adreno/` | `gen70900_aqe.fw`, `gen70900_sqe.fw`, `gen70900_zap.mbn`, `gmu_gen70900.bin` | **必选** | ColorOS 14.1 `/vendor/firmware/` |
| `firmware/novatek/` | `caihong_nt36532_csot.bin` | **必选** | ColorOS 14.1 `/vendor/firmware/` |
| `firmware/bluetooth/` | `hmtbtfw20.tlv`, `hmtnv20.bin` | **必选** | ColorOS 14.1 `/vendor/bt_firmware/image/` |
| `firmware/wcn7850/` | `amss.bin`, `m3.bin`, `regdb.bin`, `bdwlan.elf` | **必选** | ColorOS 14.1 `/vendor/firmware_mnt/image/kiwi/` 或 `/odm/firmware/` |

### 3.3 可选：自定义设备标识（不设则自动使用安全默认值）

```bash
export UNIXNU_UNIQUE_CHIP_ID="00000001"
export OPD_SERIAL_NUMBER="OPD240400001"
# 如需指定本地管理 MAC（12 位十六进制），可取消注释：
# export OPD_WIFI_MAC="020000000001"
# export OPD_BT_MAC="020000000002"
```

### 3.4 一键校验输入文件

```bash
python3 scripts/build-opd2404-24A446.py --stage check
# 如需强制校验 15 个固件 SHA-256 与 ColorOS 14.1 参考值完全一致：
python3 scripts/build-opd2404-24A446.py --stage check --strict-hash
```

---

## 4. 按顺序执行完整构建（11 阶段）

先用 `--dry-run` 预览完整命令队列：

```bash
python3 scripts/build-opd2404-24A446.py --stage all --dry-run
```

确认无误后按顺序执行（每个阶段均可单独重跑）：

```bash
# 1) 解包 IPSW：提取 kernelcache.decompressed、DeviceTree、3 个 trustcache，以及 App/OS/SystemOS DMG
python3 scripts/build-opd2404-24A446.py --stage ipsw

# 2) 编译 WCN7850 Wi-Fi + 软件 AWDL 静态库 (nw_mainline_awdl.a)
python3 scripts/build-opd2404-24A446.py --stage awdl

# 3) 编译并签名 Adreno 750 R5 Metal 驱动 (NativeAdrenoMetal.bundle，含 SettingsScope.m)
python3 scripts/build-opd2404-24A446.py --stage metal

# 4) 编译并签名 R5 CoreAudio HAL 驱动 (ShengAudio.driver，AID2029 4 麦 + 立体声图)
python3 scripts/build-opd2404-24A446.py --stage hal

# 5) 首次安装构建带 OS.vroot/SystemOS.vroot 哈希表的根稀疏镜像
#    单系统：
python3 scripts/build-opd2404-24A446.py --stage userdata
#    双系统（保留安卓）：传入 `fastboot getvar partition-size:unixnu` 的精确字节数，例如：
#    python3 scripts/build-opd2404-24A446.py --stage userdata --unixnu-size 0x1a00000000

# 6) 配置 opd2404_ipados_defconfig、生成 64 GiB Data 种子、构建基础 XNU 12377 + 89 个板级驱动 + TianoCompress
python3 scripts/build-opd2404-24A446.py --stage xnu-base

# 7) 编译 10 个 R5 XNU 源码覆盖件 + 16 个 -Oz 零漂移 XNU 对象，重链并预链 FairPlayIOKit + AppleHIDALSService
python3 scripts/build-opd2404-24A446.py --stage kernel

# 8) 构建 AppSync 24A446 + R5 SpringBoard 界面适配 (Viewport.m + Spotlight.m) + libunixnu-ldid.dylib
python3 scripts/build-opd2404-24A446.py --stage appsync

# 9) 从用户 IPSW/源码构建全部 R5 用户态资源：
#    - 6 套 PNG 壁纸覆盖层（直接由 043-68950-668.dmg 用 sips 转换）
#    - 983 文件 Safari 设置包（043-69297-793.dmg ZBM 解码并校验原厂 AppTrustCache）
#    - R5 launchd 日志重定向缓存 (r5-logs-24A446-b61589fc)
#    - QcaBluetooth iOS 27 用户态 (BlueTool / bluetoothd / QcaBTType0.dylib)
#    - unixnu-wpa_supplicant
python3 scripts/build-opd2404-24A446.py --stage extras

# 10) 打包完整 NGPUADD2 gpuaddon.bin (<= 64 MiB)、trustcache.bundle、自定义 ADT、FAT ESP 与最终 boot.img
#     若放了 firmware/uefi/SILICIUM_UEFI_R5_13G.fd，默认同时输出：
#       - build/release-24A446/boot.img        (12.952 GiB 16 GB 主镜像)
#       - build/release-24A446/boot-4.75g.img  (4.75 GiB 通用回退镜像)
#     否则输出通用 4.75 GiB 镜像 build/release-24A446/boot.img。
python3 scripts/build-opd2404-24A446.py --stage pack
```

---

## 5. 双系统分区与安全上机启动

构建完成后，主要产物位于 `build/release-24A446/`：
- 根稀疏镜像：`userdata-root-24A446.simg`（单系统）或 `unixnu-root-24A446.simg`（双系统）
- 启动镜像：`boot.img`（以及可选的 `boot-4.75g.img`）

### 5.1 方案 A：保留安卓的 `unixnu` 双系统安装（推荐）

1. 在 Recovery / parted 下收缩 `userdata` 末尾并新建名为 **`unixnu`** 的 GPT 分区（至少 **81 GiB**，推荐 **96–128 GiB**，4 KiB 对齐）。
2. 进入 Fastboot 查询 `unixnu` 分区精确大小：
   ```bash
   fastboot getvar partition-size:unixnu
   ```
3. 使用该大小生成精确对齐的 `unixnu-root-24A446.simg`（若第 5 步尚未生成，可秒级 CoW 重切）：
   ```bash
   python3 tools/make_unixnu_simg.py \
     --input build/release-24A446/userdata-root-24A446.simg \
     --size 0x你的分区字节数 \
     --out build/release-24A446/unixnu-root-24A446.simg
   ```
4. 仅刷入 `unixnu`（完全不碰 Android `userdata`）并重启回 Fastboot：
   ```bash
   fastboot flash unixnu build/release-24A446/unixnu-root-24A446.simg
   fastboot reboot bootloader
   ```

### 5.2 方案 B：单系统刷入 `userdata`（会清空安卓数据！）

```bash
fastboot flash userdata build/release-24A446/userdata-root-24A446.simg
fastboot reboot bootloader
```

### 5.3 首次初始化与日常启动（始终用 `fastboot boot`）

```bash
fastboot boot build/release-24A446/boot.img
```

- **首次启动初始化 Data**：在平板屏幕出现 DarwinBoot 3 秒菜单时，用音量键选中 **`Install and boot`** → **`Erase Data, show Hello, boot`**（等价于传入 `data-reset=2`），完成 64 GiB 持久化 APFS Data 初始化并进入 iPadOS 27 激活引导；或者先用 `--stage pack --data-reset 2` 打一个一次性首启镜像，激活完成后换回不带 `--data-reset` 的常规 `boot.img`。
- **日常启动**：直接 `fastboot boot build/release-24A446/boot.img`，绝不覆盖 Android 原厂 `boot` 分区，重启平板即可随时回到 ColorOS。

---

## 6. Windows 用户如何编译与上机？

**编译阶段必须在 macOS 上完成**（硬依赖 Xcode `iPhoneOS.sdk`、`arm64e` Apple Clang、`codesign`、`hdiutil`、`sips`、`/usr/bin/aea` 与 `/usr/lib/libcompression.dylib`）。

Windows 用户推荐方案：
1. **云端 Apple Silicon Mac 编译 + Windows 刷机（最省事）**：按需租用 1–2 小时云 Mac（建议 80 GB 磁盘），按第 1–4 节编出 `unixnu-root-24A446.simg`（或 `userdata-root-24A446.simg`）与 `boot.img` 下载回 Windows。
2. **GitHub Actions `macos-15` 私有仓库云构建**：Fork 为**私有仓库**（严禁将专有固件或 IPSW 传到公开库），使用 `macos-15` runner 执行构建。
3. **本地 macOS 虚拟机**：至少 16 GB 内存 + 100 GB 磁盘，耗时约 1.5–2 小时。

拿到产物后，Windows 直接通过 `platform-tools` 执行 `fastboot flash unixnu ...` / `fastboot boot boot.img` 即可上机。

---

## 7. 常见问题速查

| 现象 | 排查与解决 |
| :--- | :--- |
| `./env-check.sh` 提示缺少 `7zz` 或 `ipsw` | 执行 `brew install sevenzip blacktop/tap/ipsw` |
| `--stage ipsw` 解密 `.aea` 失败 | 确保 `ipsw` 版本较新（`brew upgrade ipsw`）且主机为 macOS（含 `/usr/bin/aea`） |
| `--stage metal` 报 Rust `build-std` / `rust-src` 失败 | 执行 `rustup toolchain install nightly && rustup component add rust-src --toolchain nightly` |
| `--stage xnu-base` 提示缺少 `nw_mainline_awdl.a` | 请先完成 `--stage awdl` 再跑 `--stage xnu-base` |
| 双系统首次开机进不去 / 卡在早期存储检查 | 确认 `unixnu` 分区容量 >= 81 GiB，且首次开机使用了 `data-reset=2`（或 `Install and boot` 菜单）初始化 64 GiB Data |
| 16 GB 机型想开启 12.952 GiB 大内存 | 参考 [board/uefi/r5-13g/README.md](../board/uefi/r5-13g/README.md) 编译 `SILICIUM_UEFI_R5_13G.fd` 放入 `firmware/uefi/` 后重跑 `--stage pack` |
