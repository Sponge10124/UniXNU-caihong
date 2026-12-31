# UniXNU caihong (OPD2404 / OnePlus Pad Pro) — iPadOS 27.0.1 (`24A446`)

[中文](README.zh-CN.md)

Device board repository for **OnePlus Pad Pro (`OPD2404` / `caihong`, Qualcomm SM8650 / Adreno 750 / WCN7850)** running native **`arm64e` iPadOS 27.0.1 (`24A446`, `iPad17,3` / `J820AP`)** on top of [UniXNU](https://github.com/UniXNU/UniXNU) and modeled after [UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng).

> **Clean Open-Source Repository**: No personal serial numbers, ECID/UDID, real Wi-Fi/Bluetooth MACs, personal device dumps, Apple IPSWs, or Qualcomm/OnePlus proprietary firmware binaries are included. See [docs/PRIVACY_AND_BUILD_AUDIT.md](docs/PRIVACY_AND_BUILD_AUDIT.md).

## Hardware & Feature Status (iPadOS 27.0.1 / `24A446` R5)

| Feature | Status | Details |
| :--- | :--- | :--- |
| CPU & Memory | ✅ Working | SM8650 8-core native 16 KiB `arm64e` (`xnu-12377.121.6`), Edge scheduler, DVFS; universal **4.75 GiB** RAM profile + guarded **12.952 GiB** L1[0] physmap aperture expansion on 16 GB RAM models |
| GPU (Metal & GLES) | ✅ Working | Adreno 750 (`NativeMetal` + bundled open-source MIT `arm64e` Mesa), R5 simple-sysmem linear pass path, QuartzCore triple-buffered pacing, `IOGLESMetalBundleName=AppleMetalGLRenderer` |
| Internal Display | ✅ Working | 3000×2120 120 Hz, `display-rotation=270`, DPU 10.0 direct scanout, KTZ8866 backlight |
| Storage & Dual-Boot | ✅ Working | Native UFS 4.0 root with **`unixnu`-first GPT lookup** (supports preserving Android `userdata` on a dedicated `unixnu` partition, or full-`userdata` install), persistent 64 GiB APFS Data (`data-persist=2 data-fua=1`) |
| Touch & Input | ✅ Working | Novatek NT36532 SPI multi-touch, hardware buttons, magnetic Pogo keyboard cover |
| Auto-Rotation & Sensors | ✅ Working | ADSP QMI/SEE 6-axis IMU + magnetometer/compass (`/product/compass`), J522 CoreMotion identity (`product-id`) |
| USB-C | ✅ Working | DWC3 Device (`usbmuxd` / `idevicesyslog`) + xHCI Host |
| Wi-Fi & AirDrop | ✅ Working | WCN7850 (`Ath12kWifi` + `unixnu-wpa_supplicant`), Software AWDL + HW datapath |
| Bluetooth | ✅ Working | WCN7850 UART H4 (`QcaBluetooth` iOS 27 port: `BlueTool`, `bluetoothd`, `QcaBTType0.dylib`) |
| Audio & Microphone | ✅ Working | Speakers + 4-channel logical / 2-channel physical mic graph, `ShengAudio.driver` HAL (`AID2029`, inverse dB controls, capture safety offset) |
| Wallpaper & Safari Settings | ✅ Working | 6 PNG/CAML stock wallpaper overlays (`iPadOS_17` + `Lake` × 2 sizes), dynamic HEIF photo wallpaper fallback, complete 983-file `MobileSafariSettings.bundle` |
| AppSync & UI Extensions | ✅ Working | `UniXNUAppSync` 24A446 (`AppSync.m` + `Signing.m` + R5 `Viewport.m` + `Spotlight.m`), `libunixnu-ldid.dylib`, `FairPlayIOKit` + `NativeAES` |
| Video Decode | ⚠️ Experimental | `QcomIris` (SM8650 VPU33) + `VtParavirt` compiled into kernel (`opd2404-iris33=0 vt-paravirt=0` by default in R5 for stability) |
| Battery & Telemetry | ✅ Working | PMIC GLINK battery reporting (`ShengBattery`); 67 W proprietary SuperVOOC negotiation not implemented |
| Camera | ⛔ Not Wired | Stock ISP/sensor driver is not wired to `cameracaptured` |

---

## 1. Host Prerequisites (macOS)

Recommended host: **Apple Silicon Mac** with Xcode + iOS Platform SDK installed (~60 GB free disk space recommended).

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

## 2. Device-Side & Proprietary Input Preparation

Prepare the following files from **your own** OPD2404 tablet (ColorOS 14.1) and official Apple servers:

1. **Official Apple IPSW**: Download `iPad17,1,iPad17,2,iPad17,3,iPad17,4_27.0.1_24A446_Restore.ipsw` (see [ipsw/README.txt](ipsw/README.txt) for the official Apple CDN URL) and place it at:
   ```text
   ipsw/iPad17,1,iPad17,2,iPad17,3,iPad17,4_27.0.1_24A446_Restore.ipsw
   ```
2. **Prebuilt UEFI + Proprietary Device Firmware** (identical 15 required files as the `ipados-18.6.2` branch; see [firmware/README.md](firmware/README.md) and [proprietary-files.txt](proprietary-files.txt)):
   - `firmware/uefi/{SILICIUM_UEFI.fd,caihong.dtb}` *(required universal 4.75 GiB FD + stock DTB)*
   - `firmware/uefi/SILICIUM_UEFI_R5_13G.fd` *(optional: enables 12.952 GiB RAM on 16 GB models; source patches in [board/uefi/r5-13g/](board/uefi/r5-13g/))*
   - `firmware/pad-info/{live.dtb,vpu33_4v.mbn}`
   - `firmware/adreno/{gen70900_aqe.fw,gen70900_sqe.fw,gen70900_zap.mbn,gmu_gen70900.bin}`
   - `firmware/novatek/caihong_nt36532_csot.bin`
   - `firmware/bluetooth/{hmtbtfw20.tlv,hmtnv20.bin}`
   - `firmware/wcn7850/{amss.bin,m3.bin,regdb.bin,bdwlan.elf}`
3. **Optional Per-Device Identity (Environment Variables)**:
   ```bash
   export UNIXNU_UNIQUE_CHIP_ID="00000001"   # 8- or 16-hex seed for IOPlatformUUID / AKS identity
   export OPD_SERIAL_NUMBER="OPD240400001"   # Optional custom serial
   # Optional explicit 12-hex MACs; if unset, deterministic locally-administered MACs are derived from UNIXNU_UNIQUE_CHIP_ID
   # export OPD_WIFI_MAC="020000000001"
   # export OPD_BT_MAC="020000000002"
   ```
4. **Verify all prepared inputs before building**:
   ```bash
   python3 scripts/build-opd2404-24A446.py --stage check
   ```

---

## 3. Step-by-Step Build from a Clean Clone

> **Important build order**: Run `--stage ipsw` and `--stage awdl` **before** `--stage xnu-base`, because `build-opd2404-24A446-board.py` links `nw_mainline_awdl.a`.

### Standalone Components (Work Immediately After `git clone`, No IPSW Required)

```bash
# 1. WCN7850 Wi-Fi + Software AWDL static library (nw_mainline_awdl.a)
python3 scripts/build-opd2404-24A446.py --stage awdl

# 2. Adreno 750 Metal driver (NativeAdrenoMetal.bundle, R5 simple-sysmem + SettingsScope.m)
python3 scripts/build-opd2404-24A446.py --stage metal

# 3. CoreAudio HAL plug-in (ShengAudio.driver, R5 AID2029 4-ch mic + stereo speaker graphs)
python3 scripts/build-opd2404-24A446.py --stage hal
```

### Full System & R5 `boot.img` (After Placing IPSW + `firmware/`)

```bash
# 1. Extract & verify 24A446 kernelcache, DeviceTree, trustcaches, AppOS/OS/SystemOS DMGs
python3 scripts/build-opd2404-24A446.py --stage ipsw

# 2. Build verified SHNGROOT v2 root sparse image (first install only;
#    for dual-boot preserving Android, pass --unixnu-size 0x... from `fastboot getvar partition-size:unixnu`)
python3 scripts/build-opd2404-24A446.py --stage userdata
# Dual-boot example:
# python3 scripts/build-opd2404-24A446.py --stage userdata --unixnu-size 0x1a00000000

# 3. Configure & build base XNU 12377.121.6 + all 89 OPD2404 R5 board drivers + 64 GiB Data seed
python3 scripts/build-opd2404-24A446.py --stage xnu-base

# 4. Compile 10 R5 XNU overrides + 16 -Oz XNU objects, relink & prelink with FairPlayIOKit + AppleHIDALSService
python3 scripts/build-opd2404-24A446.py --stage kernel

# 5. Build AppSync 24A446 + R5 SpringBoard UI adapter (Viewport.m + Spotlight.m)
python3 scripts/build-opd2404-24A446.py --stage appsync

# 6. Build R5 userland extras (6 PNG wallpapers, 983-file Safari settings, launchd logs, QcaBluetooth, wpa_supplicant)
python3 scripts/build-opd2404-24A446.py --stage extras

# 7. Pack NGPUADD2 gpuaddon.bin, trustcache.bundle, per-user ADT, FAT ESP & final boot.img
#    (Add `--data-reset 2` on first install to initialize 64 GiB Data and show iPadOS Hello setup)
python3 scripts/build-opd2404-24A446.py --stage pack
```

Or preview the full 11-stage command plan with `--dry-run`:

```bash
python3 scripts/build-opd2404-24A446.py --stage all --dry-run
```

---

> **Hardware SKU & Dual-Boot Note**:
> - `RootLayout.h` searches the GPT for a partition named `unixnu` **first** and falls back to `userdata` only if `unixnu` does not exist — letting you keep ColorOS/Android intact on a resized `userdata` while giving iPadOS its own `unixnu` partition (minimum ~81 GiB; 96–128 GiB recommended).
> - Default `[userdata]` LBAs (`first_lba=3769068, last_lba=123786234`, ~457.83 GiB) and `caihong.dtb` (16 GB RAM) come from a **512 GB / 16 GB** reference device. For 128 GB / 256 GB storage, update `[userdata]` LBAs; for 8 GB / 12 GB RAM, use the universal 4.75 GiB profile (`SILICIUM_UEFI.fd`) with your own device's `caihong.dtb`.

## 4. Safe Booting & Flashing

```bash
# First install — Option A: Dual-boot on dedicated `unixnu` partition (preserves Android!)
# fastboot flash unixnu build/release-24A446/unixnu-root-24A446.simg
# fastboot reboot bootloader

# First install — Option B: Single-OS on `userdata` (WARNING: erases Android userdata!)
# fastboot flash userdata build/release-24A446/userdata-root-24A446.simg
# fastboot reboot bootloader

# Recommended: temporary RAM boot (never overwrites your Android boot partition!)
fastboot boot build/release-24A446/boot.img
```

> **Safety Note**: Always test new builds with `fastboot boot` first. On first install, either select **"Install and boot → Erase Data, show Hello, boot"** in the DarwinBoot menu or pack a one-time init image with `--data-reset 2`; never pass `data-reset` on subsequent daily boots.

## License

Licensed under [BSD-2-Clause-Patent](LICENSE), following upstream [UniXNU](https://github.com/UniXNU/UniXNU).
