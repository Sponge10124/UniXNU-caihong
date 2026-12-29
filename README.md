# UniXNU caihong (OPD2404 / OnePlus Pad Pro)

[中文](README.zh-CN.md)

Device board repository for **OnePlus Pad Pro (`OPD2404` / `caihong`, Qualcomm SM8650 / Adreno 750 / WCN7850)** running native **`arm64e` iPadOS 18.6.2 (`22G100`, `iPad16,5` / `J720AP`)** on top of [UniXNU](https://github.com/UniXNU/UniXNU) and inspired by [UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng).

> **Clean Open-Source Repository**: No personal serial numbers, ECID/UDID, real Wi-Fi/Bluetooth MACs, personal device dumps, Apple IPSWs, or Qualcomm/OnePlus proprietary firmware binaries are included. See [docs/PRIVACY_AND_BUILD_AUDIT.md](docs/PRIVACY_AND_BUILD_AUDIT.md).

## Hardware & Feature Status (iPadOS 18.6.2 / `22G100`)

| Feature | Status | Details |
| :--- | :--- | :--- |
| CPU | ✅ Working | SM8650 8-core `arm64e` (native 16 KiB), Edge scheduler, DVFS, thermal caps (94 °C) |
| GPU | ✅ Working | Adreno 750 (`NativeMetal` + prebuilt open-source MIT `arm64e` Mesa), DCVS, GMEM clear |
| Internal Display | ✅ Working | 3000×2120 120 Hz, `display-rotation=270`, DPU 10.0 scanout, 250 Hz KTZ8866 backlight smoothstep |
| Video Decode | ✅ Working | `QcomIris` (SM8650 VPU33) + VideoToolbox |
| Storage | ✅ Working | Native UFS 4.0 root, persistent 64 GiB APFS Data (`data-persist=2`) |
| Touch & Input | ✅ Working | Novatek NT36532 SPI touch, buttons, Pogo keyboard cover |
| Auto-Rotation & Sensors | ✅ Working | ADSP QMI/SEE `icm4x607` 6-axis IMU, Report 5 + `0xff15/2` timestamp, J522 CoreMotion `hw_type=199`, portrait blur fix |
| USB-C | ✅ Working | DWC3 Device (`usbmuxd` / `idevicesyslog`) + xHCI Host |
| Wi-Fi & AirDrop | ✅ Working | WCN7850 (`Ath12kWifi`), software AWDL + HW datapath |
| Bluetooth | ✅ Working | WCN7850 UART H4 (`QcaBluetooth` iOS 18 port) |
| Audio & Microphone | ✅ Working | 6-speaker + dual-mic WCD939x SoundWire TX, `ShengAudio.driver` HAL (AID 2022, independent capture clock, `kMicSource` + `scci` 4B fix) |
| Wallpaper / PosterBoard | ✅ Working | VFS >255B cache path compaction, Class D xattr emulation, 1-worker Jetsam guard, persistent MSL cache, landscape preview pairing |
| AppSync (Sideload) | ✅ Working | `UniXNUAppSync` 22G100 (`Signing.m` + `ldid` Seatbelt fixes) |
| Battery & Telemetry | ✅ Working | Dual-gauge battery reporting, charging power telemetry |
| Camera | ⛔ Not Wired | Stock camera driver is compile-checked only, not connected to `cameracaptured` |

---

## Prerequisites (Host Mac)

Recommended host: **Apple Silicon Mac** running macOS with Xcode + iOS Platform SDK installed.

```bash
# 1. Xcode & Command Line Tools
xcode-select --install
sudo xcode-select -s /Applications/Xcode.app/Contents/Developer

# 2. Homebrew dependencies
brew install llvm mtools dtc android-platform-tools libimobiledevice

# 3. Rust nightly + rust-src (required for arm64e-apple-ios NativeMetal)
curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh
rustup toolchain install nightly
rustup component add rust-src --toolchain nightly

# 4. Verify host environment
./env-check.sh
```

---

## Device-Side & Proprietary Input Preparation

Before building, prepare the following files from **your own** OPD2404 tablet (ColorOS 14.1) and official Apple servers:

1. **Official Apple IPSW**: Download `iPad_Pro_M4_18.6.2_22G100_Restore.ipsw` and place it at:
   ```text
   ipsw/iPad_Pro_M4_18.6.2_22G100_Restore.ipsw
   ```
2. **Proprietary Device Firmware**: Extract from your own OPD2404 device and place under `firmware/` matching [firmware/README.md](firmware/README.md) and [proprietary-files.txt](proprietary-files.txt):
   - `firmware/uefi/{SILICIUM_UEFI.fd,caihong.dtb}`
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
4. **Verify all prepared inputs**:
   ```bash
   python3 scripts/check-device-prep.py
   ```

---

## Building from a Clean Clone

### Individual Standalone Components (No IPSW Needed Yet)

```bash
# 1. WCN7850 Wi-Fi + Software AWDL static library (nw_mainline_awdl.a)
python3 scripts/build-opd2404-22G100.py --stage awdl

# 2. Adreno 750 Metal driver (NativeAdrenoMetal.bundle, uses bundled open-source MIT arm64e Mesa)
python3 scripts/build-opd2404-22G100.py --stage metal

# 3. CoreAudio HAL plug-in (ShengAudio.driver with all 22G100 mic/speaker patches)
python3 scripts/build-opd2404-22G100.py --stage hal
```

### Full System & Boot Image Build (Requires Prepared IPSW + Firmware)

```bash
# 1. First install only: build userdata root image from Apple IPSW
python3 scripts/build-opd2404-22G100.py --stage userdata

# 2. Build baseline XNU tree & release-22G100 artifacts
python3 scripts/build-opd2404-22G100.py --stage xnu-base

# 3. Build AppSync 22G100 payload
python3 scripts/build-opd2404-22G100.py --stage appsync

# 4. Build latest OPD2404 22G100 boot.img (Build 041) with full host regression checks
#    Replace COUNTER,UTC with your tablet's measured PMIC counter and current UTC timestamp.
python3 scripts/build-opd2404-22G100.py --stage rebuild --build 041 --rtc-anchor COUNTER,UTC
```

Or dry-run the entire sequence first to inspect every command:

```bash
python3 scripts/build-opd2404-22G100.py --stage all --rtc-anchor 10000,1798400000 --dry-run
```

---

## Safe Booting & Flashing

```bash
# First install only (WARNING: erases userdata or target dual-boot partition!)
# fastboot flash userdata build/release-22G100/userdata-root-22G100.simg
# fastboot reboot bootloader

# Recommended: temporary RAM boot (never overwrites your Android boot partition!)
fastboot boot build/rebuild-041-*/boot.img
```

> **Safety Note**: Always test new builds with `fastboot boot` first. Never pass `data-reset=1` unless you intentionally want to wipe the iPadOS Data volume.

## License

Licensed under [BSD-2-Clause-Patent](LICENSE), following upstream [UniXNU](https://github.com/UniXNU/UniXNU).
