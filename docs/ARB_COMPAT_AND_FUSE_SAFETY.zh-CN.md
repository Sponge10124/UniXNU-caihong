# 一次熔断与未熔断通用启动原理及熔断安全说明（OPD2404 / `caihong`）

本文档说明主线已合入的 **未熔断（ARB=0 / ColorOS 14.1）与一次熔断（ARB=1 / ColorOS 15+）通用启动链**（来自下游贡献者 [dhcm001/UniXNU-caihong (`public-22g100-boot`)](https://github.com/dhcm001/UniXNU-caihong/tree/public-22g100-boot)）的技术逻辑、构建命令，以及最关键的 **防误熔断安全红线**。

---

## 1. 先说最重要的结论：启动或刷入会改变熔断状态吗？

**先看结论表（请所有未熔断设备用户务必先核对再操作）：**

| 操作 | 会改变熔断（ARB）状态吗？ | 原因说明 |
| :--- | :--- | :--- |
| `fastboot boot boot-ufswake-vroot-v2.img`（或主线任意 `boot.img`） | **❌ 绝对不会** | 仅加载到 RAM 临时运行，**不写 UFS 上任何固件或引导分区**；`SILICIUM_UEFI.fd`、`ufswake.efi` 和 `kernel.macho` 全部运行在非安全世界（Non-Secure EL1/EL2），硬件上无权写高通 QFPROM 熔丝。 |
| `fastboot boot boot-resetdata-v2.img`（`data-reset=1` 恢复镜像） | **❌ 绝对不会** | 仅重置 iPadOS Data 覆盖层（`SHNGDATA`），不触碰任何 Android/高通底层固件分区或熔丝。 |
| 镜像使用 `--header_version 2 --os_version 16.0.0 --os_patch_level 2026-07` | **❌ 绝对不会** | 这些是传给 ABL 解析本次 RAM 镜像的 Android boot 头部元数据，**不是**高通 XBL/TZ 签名固件里的硬件防回滚（ARB）索引；`fastboot boot` 不落盘，不会触发 QFPROM 烧写。 |
| `ufswake.efi` 发送 `UIC 0x18 (DME_HIBERNATE_EXIT)` | **❌ 绝对不会** | 经逐行审计 [`tools/arb-compat/ufswake.c`](../tools/arb-compat/ufswake.c)，它只把 UFS 控制器 MMIO `0x1d84000` 设为 UC 并发送一条退出休眠的 UniPro 链路命令，**不写 UFS 闪存、不复位 HCE、不调用任何 TrustZone SMC**。 |
| `fastboot flash userdata <userdata-root.simg>` 或 `fastboot flash unixnu <userdata-root.simg>` | **❌ 绝对不会** | 仅写入用户数据/双系统分区，不包含任何高通 XBL/ABL/TZ 底层固件镜像，不会触发 QFPROM 熔丝变化。（**注意：会清空目标分区原有数据，务必提前备份！**） |
| 只读提取自己平板当前的 15 个 `firmware/` 文件与 `/sys/firmware/fdt` | **❌ 绝对不会** | 纯只读操作，不会修改设备任何分区或熔丝。 |
| **⛔ 刷入 ColorOS 15 / 16 / 17 官方全量包、OTA、9008 线刷包，或单独刷入高版本 `xbl` / `xbl_config` / `abl` / `tz` / `hyp` / `devcfg` / `keymaster` / `aop` / `uefisecapp` 分区** | **⚠️ 会永久熔断（不可逆！）** | 高通 SM8650 的 QFPROM ARB 熔丝**只会在冷启动运行高版本官方签名的 XBL/TZ/ABL 等底层安全固件时**由 Secure World（EL3/TZ）烧写拉高（0 → 1）。**未熔断设备严禁为了提取固件或测试而升级/刷入高版本 ColorOS 底层分区！** |
| **⛔ 执行 `fastboot flash boot` / `vendor_boot` / `init_boot` / `dtbo` / `vbmeta` / `abl` / `xbl`** | **⛔ 严禁执行** | 不仅会破坏原厂 Android 启动，一旦误刷高版本固件分区就可能导致永久熔断或变砖。 |

> **给未熔断（ARB=0）用户的三条保命铁律**：
> 1. 永远只用 `fastboot boot` 启动 iPadOS，**绝不 `fastboot flash boot`**。
> 2. 首次安装只刷 `userdata`（或双系统的 `unixnu`）分区，**绝不刷任何其他分区**。
> 3. 提取 `firmware/` 15 个文件时，**只从你平板当前已有系统（或对应同版本 ColorOS 14.1 解包）中只读提取**，切勿把未熔断平板升级到 ColorOS 15+ 或刷入高版本底包。

---

## 2. 为什么同一份镜像能同时在「未熔断」和「一次熔断」设备上启动？

相比原本仅在 ColorOS 14.1（未熔断）上验证的 `header_version=0` 镜像，合入主线的通用启动链（`tools/arb-compat/` + `--stage arb-boot`）解决了 4 个核心差异：

### 2.1 UFS 唤醒驱动（`tools/arb-compat/ufswake.c` / `ufswake.efi`）
- **问题**：在 ColorOS 15+（一次熔断 / ARB=1）的 ABL 交接给 UEFI 后，SM8650 UFS 控制器（`0x1d84000`）停留在 **UniPro Hibernate** 状态——时钟和 PHY 都在，但 UTP 不会消费请求门铃（`doorbell=1, IS=0`），导致 XNU `NativeUfs` 在 `root step 1 (NOP OUT)` 超时（`0xe00002d6`）。
- **解法**：`ufswake.efi`（v10，仅 3,584 B）在 XNU 启动前：
  1. 通过 `EFI_CPU_ARCH_PROTOCOL->SetMemoryAttributes(0x1d84000, 0x3000, EFI_MEMORY_UC)` 映射控制器 MMIO；
  2. 等待 `HCS (0x30) & 8`（UCRDY）；
  3. 仅发一条 `UIC 0x18 (DME_HIBERNATE_EXIT)` 并等待 `IS (0x20)` 完成位后立即返回。
  4. **不复位 HCE、不发 `DME_LINK_STARTUP`、不碰 SMMU**（避免触发 900E 崩溃）。
- **对未熔断设备的影响**：在未熔断（ColorOS 14.1）设备上，发送 `DME_HIBERNATE_EXIT` 是幂等且安全的链路唤醒操作，不会破坏 UFS 状态。

### 2.2 DXE 固件卷注入（`tools/arb-compat/fv_inject.py`）
- **问题**：EDK2 的 `Defer3rdPartyImageLoad`（`SecurityStubDxe`）会在 `EndOfDxe` 之前拦截所有来自 FAT 分区的第三方 EFI 驱动，导致直接放在 `CAIHONGESP` 里的 `[[driver]]` 从未执行。
- **解法**：`fv_inject.py` 将 `ufswake.efi` 直接注入 `SILICIUM_UEFI.fd` 内层 LZMA 压缩的 DXE 固件卷（FFS 类型 `EFI_FV_FILETYPE_APPLICATION (0x09)`，GUID `c41b0f6e-7d2a-4c5b-9f31-8a6e2d4c1b77`，内层 FV 扩容 `0x2000` 并重算全部头校验）。随后在 `unixnu.toml` 中通过：
  ```toml
  [[driver]]
  path = "fv:c41b0f6e-7d2a-4c5b-9f31-8a6e2d4c1b77"
  connect = false
  ```
  以 `IMAGE_FROM_FV -> ALWAYS_EXECUTE` 身份在进入 XNU 前稳定执行。

### 2.3 Android Boot `header_version=2` 统一封装（`tools/arb-compat/make_boot.py`）
- **问题**：ColorOS 15+（一次熔断）ABL 对 `header_version=0` 或 `header_version=4` 的 `fastboot boot` 镜像不会使用镜像自带的 ramdisk（`v4` 会尝试拼 `vendor_boot_a + init_boot_a`）。
- **解法**：统一采用 **`header_version=2`**，将纯 gzip 的 `BootShim + 注入 ufswake 后的 SILICIUM_UEFI.fd` 放入 `--kernel`，`UNXNFAT1` 压缩 FAT 放入 `--ramdisk`，设备匹配的真实 DTB 放入 `--dtb`（`--base 0 --kernel_offset 0x8000 --ramdisk_offset 0x1000000 --tags_offset 0x1e00000 --pagesize 4096 --os_version 16.0.0 --os_patch_level 2026-07`）。经实机验证，**未熔断与一次熔断 ABL 均能直接加载该 v2 镜像的自包含 ramdisk**。

### 2.4 Full-Envelope VerifiedRoot 与 Data 恢复镜像（可选）
- **Manifest v1 `userdata` 兼容（`build_vroot_full.py` + `pack_vroot_full.py`）**：如果你的 `userdata`/`unixnu` 分区是 manifest v1（`SHNGROOT` 不含 `<window>.vroot` 对象），header-only 的 `kernel.macho.vroot`（1,152 B）会卡在 `root step 3 (stage=policy table object / result=0x2bc)`。加上 `--full-vroot` 会从本地 `userdata-root*.simg` 计算全量 4 KiB SHA-256 哈希表并核验签名摘要（96.3 MB），同时将 payload FAT32 扩至 **224 MiB**，无需重刷 `userdata`。
- **Data 覆盖层一键重置（`pack_resetdata.py` / `--with-reset`）**：生成带 `data-reset=1` 的一次性恢复镜像 `boot-resetdata-v2.img`；当 `SHNGDATA` 意外损坏（日志出现 `errno 92` / `corrupt container`）时临时 `fastboot boot` 一次即可重建 Data 卷，不影响 OS/SystemOS 与 vroot。
- **8 GB / 12 GB / 16 GB 内存 DTB 匹配**：打包 `--dtb` 必须传入**与你平板内存容量一致的真实设备树**（例如从本机 Recovery `/sys/firmware/fdt` 提取的 `firmware/pad-info/live.dtb`），不可把 16 GB 的 DTB 直接用于 8 GB 平板。

---

## 3. 在主线中一键构建通用（ARB=0 & ARB=1）启动镜像

先完成主线的 `--stage baseline` 或 `--stage rebuild --build 041 ...`，然后执行新增的 `--stage arb-boot`：

### 情况 A：标准主线（manifest v2 `userdata`，保持现有 `vroot`）

```bash
python3 scripts/build-opd2404-22G100.py --stage arb-boot --build 041 \
  --dtb firmware/pad-info/live.dtb --with-reset
```

### 情况 B：Manifest v1 `userdata` / 双系统 `unixnu`（启用 full-envelope `vroot`，224 MiB FAT32）

```bash
python3 scripts/build-opd2404-22G100.py --stage arb-boot --build 041 \
  --dtb firmware/pad-info/live.dtb \
  --simg /path/to/userdata-root-22G100.simg \
  --full-vroot --with-reset
```

产物位于 `build/arb-boot-041/`：
- `boot-ufswake-vroot-v2.img`：日常启动主镜像（一次熔断 & 未熔断均可用）
- `boot-resetdata-v2.img`：仅当 Data 卷损坏时使用一次的恢复镜像

安全启动命令：

```bash
fastboot boot build/arb-boot-041/boot-ufswake-vroot-v2.img
```

---

## 4. 贡献者与许可证归属

- **核心原理与工具链贡献**：[dhcm001/UniXNU-caihong (`public-22g100-boot`)](https://github.com/dhcm001/UniXNU-caihong/tree/public-22g100-boot) / `caihong-22G100 contributors`
- **主线移植与集成**：[Sponge10124/UniXNU-caihong](https://github.com/sponge10124/UniXNU-caihong)
- **更上游框架**：[UniXNU/UniXNU](https://github.com/UniXNU/UniXNU)、[UniXNU/UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng)、`breezeczz`、`NativeMetal`、`Mesa`、`EDK2`
- **许可证边界**：详见根目录 [`NOTICE.md`](../NOTICE.md)（`tools/arb-compat/*` 保留原 `MITNC-1.1`，主线其余代码与补丁保持 `BSD-2-Clause-Patent`）。
