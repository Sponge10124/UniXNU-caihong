# OPD2404 Proprietary Firmware Inputs

No Qualcomm, OnePlus, or Apple proprietary firmware binaries are stored in this repository.
Each subdirectory below contains a `manifest.json` pinning exact file sizes and SHA-256 digests, and `../proprietary-files.txt` lists all required inputs.

Extract these files from **your own** OnePlus Pad Pro (`OPD2404` / SM8650, ColorOS 14.1) and place them at the exact paths below:

| Directory | Required Files | Typical Source on Device / Stock ROM |
| :--- | :--- | :--- |
| `firmware/uefi/` | `SILICIUM_UEFI.fd`, `caihong.dtb` | Built from OPD2404 Mu-Silicium UEFI / extracted stock DTB |
| `firmware/pad-info/` | `live.dtb`, `vpu33_4v.mbn` | `/sys/firmware/fdt` on running OPD2404; `/vendor/firmware/vpu33_4v.mbn` |
| `firmware/adreno/` | `gen70900_aqe.fw`, `gen70900_sqe.fw`, `gen70900_zap.mbn`, `gmu_gen70900.bin` | `/vendor/firmware/` on ColorOS 14.1 |
| `firmware/novatek/` | `caihong_nt36532_csot.bin` | `/vendor/firmware/` (Novatek NT36532 CSOT touch firmware) |
| `firmware/bluetooth/` | `hmtbtfw20.tlv`, `hmtnv20.bin` | `/vendor/bt_firmware/image/` (WCN7850 Bluetooth rampatch & NVM) |
| `firmware/wcn7850/` | `amss.bin`, `m3.bin`, `regdb.bin`, `bdwlan.elf` | `/vendor/firmware_mnt/image/kiwi/` or `/odm/firmware/` (WCN7850 Wi-Fi) |

After placing the files (and Apple's `ipsw/iPad_Pro_M4_18.6.2_22G100_Restore.ipsw`), run:

```bash
python3 scripts/check-device-prep.py
```

to validate every file's presence and SHA-256 checksum before starting a build.
