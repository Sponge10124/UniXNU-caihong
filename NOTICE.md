# NOTICE / 上下游贡献者与第三方许可证声明

本仓库（`Sponge10124/UniXNU-caihong`）主线代码与上游补丁遵循 **BSD-2-Clause-Patent**（见根目录 [`LICENSE`](LICENSE)）；合入自下游 `dhcm001/UniXNU-caihong`（`public-22g100-boot`）的独立启动链工具位于 [`tools/arb-compat/`](tools/arb-compat/)，保留其原有 **MITNC-1.1** 许可证（见 [`tools/arb-compat/LICENSE-MITNC-1.1`](tools/arb-compat/LICENSE-MITNC-1.1)）。

---

## 1. 上游贡献者（Upstream）

| 项目 / 贡献者 | 仓库 / 位置 | 主要贡献 | 许可证 |
| :--- | :--- | :--- | :--- |
| **UniXNU** | [UniXNU/UniXNU](https://github.com/UniXNU/UniXNU) (`upstream/UniXNU/`) | 核心 XNU 移植框架、内核补丁体系、`unixnu` 构建工具链、`ShengUfs` / `DarwinBoot` / `BootWatchdogPolicy` | BSD-2-Clause-Patent |
| **UniXNU-sheng** | [UniXNU/UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng) | 开源板级仓库组织规范、隐私脱敏与专有固件剥离模板 | BSD-2-Clause-Patent |
| **breezeczz (`caihong`)** | `upstream/breezeczz-caihong/` | SM8650 / 一加平板 Pro（OPD2404 / `caihong`）早期板级适配、设备树与驱动参考 | BSD-2-Clause-Patent |
| **NativeMetal (`fuxi`)** | `metal/NativeMetal-fuxi/` | Adreno 740/750 原生 `arm64e` Metal 驱动实现 | 按各子目录声明 |
| **Mesa (`freedreno` / NIR / IR3)** | `metal/mesa-prebuilt/` | 开源 Adreno 着色器编译器静态库与生成头 | MIT |
| **Ath12kWifi & QcaBluetooth** | `drivers/ath12k-wifi-awdl/`, `upstream/QcaBluetooth/` | 高通 WCN7850 Wi-Fi / 软件 AWDL 与 UART H4 蓝牙驱动 | 按各子目录声明 |
| **Mu-Silicium / EDK2** | `board/uefi/` | SM8650 UEFI 引导框架、`BootShim`、`mkbootimg.py` 与 `TianoCompress` | BSD-2-Clause-Patent |

---

## 2. 本主线仓库（Mainline）

| 贡献者 | 仓库 | 主要贡献 | 许可证 |
| :--- | :--- | :--- | :--- |
| **Sponge10124** | [Sponge10124/UniXNU-caihong](https://github.com/sponge10124/UniXNU-caihong) | OPD2404 原生 `arm64e` iPadOS 18.6.2 (`22G100`) 完整移植、Build 001–041 显示/GPU/壁纸/自动旋转/双麦音频/侧载/温控修复、干净克隆构建管线与脱敏开源整理 | BSD-2-Clause-Patent |

---

## 3. 下游合入贡献者（Downstream）

| 贡献者 | 来源分支 / 提交 | 合入内容 | 许可证 |
| :--- | :--- | :--- | :--- |
| **dhcm001** / **caihong-22G100 contributors** | [dhcm001/UniXNU-caihong (`public-22g100-boot`)](https://github.com/dhcm001/UniXNU-caihong/tree/public-22g100-boot) (`cb91341`) | **1. 一次熔断（ARB=1）与未熔断（ARB=0）通用启动链**（合入 `tools/arb-compat/` 并接入 `scripts/build-opd2404-22G100.py --stage arb-boot`）：<br>• `ufswake.c` / `ufswake.efi`（v10）：映射 UFS 控制器 `0x1d84000` 并发送单条 `UIC 0x18 (DME_HIBERNATE_EXIT)`，解决 ColorOS 15+ ABL 交接后 UFS 休眠导致 `root step 1: NOP OUT` 超时；<br>• `fv_inject.py`：将 `ufswake.efi` 注入 `SILICIUM_UEFI.fd` DXE 固件卷（绕过 EDK2 `Defer3rdPartyImageLoad`）；<br>• `make_boot.py`：统一 Android Boot `header_version=2` 打包（一次熔断与未熔断设备共用）；<br>• `build_vroot_full.py`、`pack_vroot_full.py`、`pack_resetdata.py`、`fatbuild.py`：full-envelope `vroot`（224 MiB FAT32）、纯 Python FAT32 构建与一次性 `data-reset=1` 恢复镜像。<br>**2. 上游构建与内核补丁**（已直接合入主线）：<br>• `opd2404-edge-pset-guard.patch`（XNU 早期 SMP `pset_array` 空指针保护）；<br>• `PANIC_CAVE_END` +0x10 适配 LLVM 20；<br>• `rust_arm64e_pac.cpp` LLVM 20/21/23 版本宏兼容与 `CARGO_NET_OFFLINE` 环境变量覆盖；<br>• `stage_baseline` 自动派生 `root.header` / `system.json` / `owner-trust.bundle` 与 `pack-opd2404-22G100.py` 无 `dtc`/`mtools` 回退及 v3/v4 ramdisk 偏移解析。 | `tools/arb-compat/*` 保留原 **MITNC-1.1**（见 `tools/arb-compat/LICENSE-MITNC-1.1`）；针对上游源码的文本补丁与主线集成遵循上游 **BSD-2-Clause-Patent**。 |

---

## 4. 版权素材声明

本仓库**不包含**任何 Apple 版权/签名素材（IPSW、userdata 镜像、编译后的 `kernel.macho` / `boot.img` / `trustcache` / `scratch-data.img`），也不包含高通 / 一加 / 联咏等厂商固件与设备树二进制。所有专有输入须由使用者从自己的合法设备或官方渠道自行准备。
