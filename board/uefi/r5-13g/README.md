# R5 13 GiB Guarded UEFI Sources

- `MemoryMapLib.c`: expands `RAM_High` aperture from 5 GiB (`0x140000000`) to 13 GiB (`0x340000000`, `0x8C0000000..0xC00000000`) for 16 GB OPD2404 tablets.
- `DarwinBoot.c`: adds cascade window fallback + 32 MiB handoff guard for the 12.952 GiB primary and 12.9526 GiB trial windows.
