# OPD2404 Proprietary Firmware Inputs

No Qualcomm, OnePlus, or Apple proprietary firmware binaries are stored in this repository.
Each subdirectory below contains a `manifest.json` pinning exact file sizes and SHA-256 digests, and `../proprietary-files.txt` lists all required inputs.

Extract these files from **your own** OnePlus Pad Pro (`OPD2404` / SM8650, ColorOS 14.1) and place them at the exact paths below (note: the 15 required firmware files are byte-for-byte identical to the `ipados-18.6.2` branch):

| Directory | Files | Required? | Typical Source on Device / Stock ROM |
| :--- | :--- | :--- | :--- |
| `firmware/uefi/` | `SILICIUM_UEFI.fd`, `caihong.dtb` | **Required** | Built from OPD2404 Mu-Silicium UEFI (5 GiB `RAM_High` universal) / stock DTB |
| `firmware/uefi/` | `SILICIUM_UEFI_R5_13G.fd` | *Optional (16 GB SKU)* | Rebuilt with `board/uefi/r5-13g/{MemoryMapLib.c,DarwinBoot.c}` for 12.952 GiB RAM |
| `firmware/pad-info/` | `live.dtb`, `vpu33_4v.mbn` | **Required** | `/sys/firmware/fdt` on running OPD2404; `/vendor/firmware/vpu33_4v.mbn` |
| `firmware/adreno/` | `gen70900_aqe.fw`, `gen70900_sqe.fw`, `gen70900_zap.mbn`, `gmu_gen70900.bin` | **Required** | `/vendor/firmware/` on ColorOS 14.1 |
| `firmware/novatek/` | `caihong_nt36532_csot.bin` | **Required** | `/vendor/firmware/` (Novatek NT36532 CSOT touch firmware) |
| `firmware/bluetooth/` | `hmtbtfw20.tlv`, `hmtnv20.bin` | **Required** | `/vendor/bt_firmware/image/` (WCN7850 Bluetooth rampatch & NVM) |
| `firmware/wcn7850/` | `amss.bin`, `m3.bin`, `regdb.bin`, `bdwlan.elf` | **Required** | `/vendor/firmware_mnt/image/kiwi/` or `/odm/firmware/` (WCN7850 Wi-Fi) |

After placing the files and Apple's official `ipsw/iPad17,1,iPad17,2,iPad17,3,iPad17,4_27.0.1_24A446_Restore.ipsw`, run:

```bash
python3 scripts/check-device-prep.py
```

to validate every file's presence and SHA-256 checksum before starting a build.
