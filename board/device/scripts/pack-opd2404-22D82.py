#!/usr/bin/env python3
"""Stage 22D82 ADT, FAT ESP payload (CAIHONGESP), uefi-chunks compressed ramdisk,
and final Android boot.img for OPD2404 (OnePlus Pad Pro / SM8650) targeting iPadOS 18.3.2 (22D82).

Local packaging & full readback verification only; NEVER flashes to any device.
"""
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import tomllib
from pathlib import Path
from types import SimpleNamespace

WORKSPACE = Path(__file__).resolve().parents[3]
TREE = WORKSPACE / 'build/unixnu-out/caihong/ipados-18.3.2-22D82/opd2404_ipados183/tree'
OUT = WORKSPACE / 'build/release-22D82'
UEFI = WORKSPACE / 'board/uefi'
FD = WORKSPACE / 'board/firmware/SILICIUM_UEFI.fd'
DTB_BOOT = WORKSPACE / 'board/firmware/caihong.dtb'
DTS_HW = WORKSPACE / 'board/device/dts/caihong.dts'
DATA_SEED = OUT / 'data-22D82.dbr'
ROOT_POLICIES = TREE / 'build/sheng-source-storage/root-policies.bin'
SENSOR_REG = TREE / 'build/native-legacy-display/sensor-registry.bin'
CHIP_ID = (WORKSPACE / 'board/hardware-info/chip-id').read_text().strip()

# Put staged TianoCompress on PATH
os.environ['PATH'] = f"{WORKSPACE / 'build/tools'}:{os.environ.get('PATH', '')}"

sys.path.insert(0, str(WORKSPACE / 'upstream/UniXNU/scripts'))
from unixnu import bootimg, devicetree, payload, ramdisk, runtime


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def shab(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def main():
    minimal = '--minimal' in sys.argv
    core_ipados = '--core-ipados' in sys.argv
    integrated_panel = '--integrated-panel' in sys.argv
    copy_panel = '--copy-panel' in sys.argv
    if copy_panel and (not core_ipados or minimal or integrated_panel):
        raise SystemExit('--copy-panel requires --core-ipados without --integrated-panel or --minimal')
    if integrated_panel and (not core_ipados or minimal):
        raise SystemExit('--integrated-panel is for the core iPadOS profile only')
    panel = integrated_panel or not (minimal or core_ipados)
    dump_prev = '--dump-prev' in sys.argv
    hid_route = '--hid-route' in sys.argv
    hid_sequence = '--hid-sequence' in sys.argv
    if hid_sequence and (not hid_route or '--data-reset' in sys.argv or dump_prev):
        raise SystemExit('--hid-sequence requires --hid-route and a normal non-resetting boot')
    if hid_route and not copy_panel:
        raise SystemExit('--hid-route requires --core-ipados --copy-panel')
    diag_hud = '--diag-hud' in sys.argv
    data_reset = '--data-reset' in sys.argv
    dump_live = '--dump-live' in sys.argv
    skip_simg = '--skip-simg-hash' in sys.argv
    kernel_src = OUT / 'kernel.macho'
    kernel_meta_path = OUT / 'kernel.json'
    addon = OUT / 'gpuaddon.bin'
    trust = OUT / 'trustcache.bundle'
    for p in (kernel_src, kernel_meta_path, addon, trust, DATA_SEED, ROOT_POLICIES, SENSOR_REG, FD, DTB_BOOT, DTS_HW):
        if not p.is_file():
            raise SystemExit(f'Missing required input: {p}')

    # Verify Data seed UUID is embedded in the kernel
    seed_id = runtime.seed_uuid(TREE, DATA_SEED)
    assert seed_id.encode() in kernel_src.read_bytes(), f'Data seed UUID {seed_id} not in kernel.macho'
    assert int.from_bytes(DATA_SEED.read_bytes()[16:24], 'little') == 64 << 30
    print(f'Verified 64 GiB Data seed UUID {seed_id} present in kernel.macho')

    # Verify RootPolicies header
    pol_hdr = ROOT_POLICIES.read_bytes()[:32]
    assert pol_hdr[:8] == b'VROOTB01' and int.from_bytes(pol_hdr[24:32], 'little') == ROOT_POLICIES.stat().st_size

    # Verify sensor registry size
    sensor_blob = SENSOR_REG.read_bytes()
    assert len(sensor_blob) == 152846

    # Compile hardware DTS for ADT generation
    work = OUT / 'pack-work'
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    hw_dtb = work / 'hardware.dtb'
    subprocess.run(['dtc', '-I', 'dts', '-O', 'dtb', '-o', str(hw_dtb), str(DTS_HW)], check=True)

    # Build 22D82 iPad16,5 (J720AP, M4 iPad Pro 13-inch) ADT config
    board_cfg = {
        'payload': {
            'dram_size': '0x80000000',
            'adt': {
                'chip_id': '8132',
                'owned_memory_size': '0x130000000',
                'packed_data_ramdisk': True,
                'persistent_data': True,
                'unique_chip_id': 'required',
                'root_match_volume_uuid': 'FFC8663E-1B08-4E9B-BB96-36CF5E4B4C59',
            },
        },
        'adt': {
            'root': {
                'string': {
                    'model': 'iPad16,5',
                    'target-type': 'J720',
                    'target-sub-type': 'J720AP',
                    'compatible': 'J720AP',
                    'serial-number': os.environ.get('OPD_SERIAL_NUMBER', 'OPD240400001'),
                },
            },
            'chosen': {
                'string': {
                    'osenvironment': 'main',
                    'crypto-hash-method': 'sha2-384',
                },
                'u32': {
                    'kernel-ctrr-to-be-enabled': 0,
                    'board-id': 12,
                    'security-domain': 1,
                    'certificate-production-status': 0,
                    'effective-production-status-ap': 0,
                    'certificate-security-mode': 1,
                    'effective-security-mode-sep': 1,
                    'amfi-only-platform-code': 1,
                    'display-scale': 2,
                    'display-rotation': 270,
                },
                'bytes': {
                    'cai-sensor-registry': sensor_blob.hex(),
                },
            },
            'product': {
                'string': {
                    'model': 'J720AP',
                    'product-name': 'iPad Pro 13-inch (M4)',
                    'product-description': 'iPad Pro 13-inch (M4)',
                    'model-number': 'A2925',
                    'artwork-display-gamut': 'sRGB',
                    'artwork-device-idiom': 'pad',
                    'compatible-device-fallback': 'iPad14,5',
                    'app-macho-architecture': 'arm64e',
                    'partition-style': 'iOS',
                    'graphics-featureset-class': 'APPLE9',
                    'graphics-featureset-fallbacks': 'APPLE8:APPLE7:APPLE6:APPLE5:APPLE4:APPLE3:APPLE3v1:APPLE2:APPLE1:GLES2,0',
                },
                'u32': {
                    'thin-bezel': 1,
                    'udid-version': 2,
                    'artwork-device-subtype': 0xac0,
                    'artwork-scale-factor': 2,
                    'device-perf-memory-class': 8,
                    'reverse-zoom-supported': 1,
                },
                'u64': {
                    'display-corner-radius': 0x10000001e,
                },
            },
            'defaults': {
                'u32': {
                    'opd2404-panel-120hz': int(panel),
                    'opd2404-dpu-vblank': int(panel),
                    'opd2404-dpu-scanout': 2 if panel else 0,
                    'opd2404-gpu-stock-dvfs': 0 if minimal else 1,
                    'opd2404-gpu-average-bw': 0 if minimal else 1,
                    'opd2404-pogo-keyboard': 0 if (minimal or core_ipados) else 1,
                    'sleep-disabled': 1,
                    'vmm-present': 1,
                    'kern.maxvnodes': 32768,
                },
            },
            'buttons': {
                'string': {
                    'compatible': 'buttons',
                    'device_type': 'buttons',
                },
                'strings': {
                    'button-names': ['hold', 'voldown', 'volup'],
                },
                'u32': {
                    'home-button-type': 2,
                },
            },
        },
        'firmware': {
            'config': 'caihong',
        },
        'bootimg': {
            'image': {
                'ramdisk_compression': 'uefi-chunks',
                'ramdisk_max_bytes': 199229440,
            },
            'max_image_bytes': 199229440,
        },
    }

    adt_bytes = devicetree.generate(
        hw_dtb, board_cfg,
        unique_chip_id=CHIP_ID,
        data=True, trust=True, addon=True, root_policies=True,
    )
    assert b'iPad16,5' in adt_bytes and b'J720AP' in adt_bytes and b'FFC8663E-1B08-4E9B-BB96-36CF5E4B4C59' in adt_bytes
    print(f'Generated 22D82 J720AP ADT: {len(adt_bytes):,} bytes')

    # Kernel command line (<= 1000 bytes), aligned with board/device/board.toml + compiled OPD2404 drivers
    if minimal:
        kernel_args = [
            '-v', 'vc-text=1', 'debug=0x14e', 'kt_fixed_zones=120', '-no_slto_panic',
            'use_contiguous_hint=0', 'native-source-storage=1', 'native-ufs-root=1',
            'offline-mobile-graphics-load=1', 'offline-mobile-graphics-client=1',
            'offline-legacy-register=1', 'offline-legacy-gop=1', 'offline-legacy-unit-scale=2',
            'offline-legacy-pm=1', 'offline-legacy-validate=1', 'offline-legacy-transfer=1',
            'offline-legacy-cpu-present=1', 'offline-legacy-phase=4',
            'offline-key-events=1', 'aks=1', 'aks-sls=3',
            'offline-hid-input=1', 'offline-hid-home=1',
            'ml-timeout-lock-panic-scale=40', 'data-persist=2',
            'vsync=60', 'disable-watchdogd=1', 'lite=1', 'log=1',
        ]
    elif core_ipados:
        kernel_args = [
            '-v', 'vc-text=1', 'debug=0x14e', 'kt_fixed_zones=120', '-no_slto_panic',
            'use_contiguous_hint=0', 'native-source-storage=1', 'native-ufs-root=1',
            'offline-mobile-graphics-load=1', 'offline-mobile-graphics-client=1',
            'offline-legacy-register=1', 'offline-legacy-gop=1', 'offline-legacy-unit-scale=2',
            'offline-legacy-pm=1', 'offline-legacy-validate=1', 'offline-legacy-transfer=1',
            'offline-legacy-cpu-present=1', 'offline-legacy-phase=4',
            'offline-key-events=1', 'aks=1', 'aks-sls=3',
            'offline-hid-input=1', 'offline-hid-home=1',
            'touch=4', 'touch-hid=1', 'touch-point=1', 'buttons=1',
            'usb=1', 'adsp=2', 'battery=1', 'usb-sdp-ma=0', 'charge-auth=0',
            'gpu-power=9', 'gpu-metal=1', 'fb-gpu=0', 'fb-bgra=1', 'fb-half=2',
            'early-retire=0', 'gpu-addon=1',
            # One composited surface, with the OPD slot mapper and its
            # per-surface GPU fences. Do not start the generic direct backend.
            *(['opd2404-dpu-detach=0', 'ca-triple-buffer=0', 'ca-free-wakeup=0']
              if integrated_panel else ['ca-triple-buffer=1', 'ca-free-wakeup=1']),
            'no-lc=1', 'smp=1', 'armcpu-spi-ipi=1', 'armcpu-self-ipi=1',
            'ml-timeout-lock-panic-scale=40', 'data-persist=2',
            # The copy profile leaves the firmware timing alone. Give the
            # compositor a whole 60 Hz tick for the rotated surface copy.
            *(['gpu-pause-us=250'] if integrated_panel else
              ['vsync=60'] if copy_panel else ['vsync=120']),
            'vsync-fixed=1', 'disable-watchdogd=1', 'lite=1', 'log=1',
        ]
        if '--touch-single' in sys.argv:
            kernel_args.append('touch-single=1')
        if dump_prev:
            kernel_args.append('dump-prev=2')
        if hid_route:
            kernel_args.append('hid-route=1')
        if hid_sequence:
            # XNU boot trace, confined to IOKit HID, UIKit, BK and SpringBoard.
            # Standard wrapping memory buffers, no panic export or file sink.
            kernel_args += ['trace=65536','trace_wrap=1','trace_typefilter=S0x523,S0x2b87,S0x2b8a,S0x2b84']
        if diag_hud:
            kernel_args.append('boot-progress=2')
        if diag_hud or dump_live:
            # BootProcessWorker.c requires this switch even for a live log.
            kernel_args.append('boot-ui-trace=1')
        if data_reset:
            kernel_args.append('data-reset=1')
        if dump_live:
            kernel_args += ['dump-live=35', 'log-input=1', 'exc-name=SpringBoard,backboardd,mobileassetd']
    else:
        kernel_args = [
            '-v', 'vc-text=1', 'debug=0x14e', 'kt_fixed_zones=120', '-no_slto_panic',
            'use_contiguous_hint=0', 'native-source-storage=1', 'native-ufs-root=1',
            'offline-mobile-graphics-load=1', 'offline-mobile-graphics-client=1',
            'offline-legacy-register=1', 'offline-legacy-gop=1', 'offline-legacy-unit-scale=2',
            'offline-legacy-pm=1', 'offline-legacy-validate=1', 'offline-legacy-transfer=1',
            'offline-legacy-cpu-present=1', 'offline-legacy-phase=4',
            'offline-key-events=1', 'aks=1', 'aks-sls=3',
            'offline-hid-input=1', 'offline-hid-home=1',
            *(['offline-hid-auto-home=10', 'offline-hid-auto-home-count=8', 'offline-hid-auto-home-interval=15']
              if '--auto-home' in sys.argv else []),
            'touch=4', 'touch-hid=1', 'touch-point=1', 'buttons=1', 'keyboard=1',
            'usb=1', 'adsp=2', 'battery=1', 'usb-sdp-ma=0', 'charge-auth=0',
            'backlight=1', 'audio=12', 'cai-sns=1', 'wifi=5', 'bluetooth=1',
            'cpufreq=4', 'dpu-scanout=2', 'no-lc=1',
            'gpu-power=9', 'gpu-metal=1', 'fb-gpu=0', 'fb-bgra=1', 'fb-half=2',
            'gpu-dcvs=1', 'early-retire=0', 'gpu-addon=1', 'ca-triple-buffer=1', 'ca-free-wakeup=1',
            'smp=1', 'armcpu-spi-ipi=1', 'armcpu-self-ipi=1', 'timebase-hz=24000000',
            'ml-timeout-lock-panic-scale=40', 'data-persist=2', 'data-fua=1',
            *(['data-reset=1'] if data_reset else []),
            'vsync=120', 'vsync-fixed=1', 'disable-watchdogd=1', 'lite=1', 'log=1',
        ]
    cmdline = payload.check_args(kernel_args)
    print(f'Kernel args ({len(cmdline)}/1000 B): {cmdline}')

    # Stage EFI/UniXNU/Payloads/
    stage = work / 'stage'
    payloads = stage / 'EFI/UniXNU/Payloads'
    payloads.mkdir(parents=True)
    staged_kernel = payloads / 'kernel.macho'
    shutil.copyfile(kernel_src, staged_kernel)

    # Patch panic screen entry probe + re-seal corecrypto POST HMAC on the MH_FILESET com.apple.kernel
    env_seal = dict(os.environ, UNIXNU_XNU_ARCH='arm64e', UNIXNU_IOS_VERSION='18.3', UNIXNU_UEFI=str(UEFI))
    subprocess.run([sys.executable, str(TREE / 'scripts/patch-xnu-entry-probe.py'),
                    str(staged_kernel), '--panic-screen', '--no-reset'], cwd=TREE, env=env_seal, check=True)
    seal_args = f'{cmdline} data-reset=1 data-reset=2'
    subprocess.run([sys.executable, str(TREE / 'scripts/seal-source-crypto-kernel.py'),
                    str(staged_kernel), '--kernel-args', seal_args], cwd=TREE, env=env_seal, check=True)

    (payloads / 'kernel.macho.adt').write_bytes(adt_bytes)
    shutil.copyfile(trust, payloads / 'kernel.macho.trustcache')
    shutil.copyfile(addon, payloads / 'kernel.macho.gpuaddon')
    shutil.copyfile(ROOT_POLICIES, payloads / 'kernel.macho.vroot')
    shutil.copyfile(DATA_SEED, payloads / 'scratch-data.img')

    # Write DarwinBoot unixnu.toml matching upstream/UniXNU/scripts/unixnu/payload.py
    unixnu_toml = (
        'version = 1\n'
        '[boot]\n'
        'timeout = 3\n'
        'default = "xnu"\n'
        '[kits]\n'
        'autoload = false\n'
        '[[entry]]\n'
        'id = "xnu"\n'
        'title = "iPadOS 18.3.2 (22D82)"\n'
        'type = "xnu"\n'
        'path = "Payloads/kernel.macho"\n'
        'initrd = "Payloads/scratch-data.img"\n'
        f'args = "{cmdline}"\n'
        '[[entry]]\n'
        'id = "install"\n'
        'title = "Install and boot"\n'
        'confirm = "ERASE all iPadOS user data and install again?"\n'
        'confirm_titles = ["Erase Data, skip Hello, boot", "Erase Data, show Hello, boot"]\n'
        'confirm_args = ["data-reset=1", "data-reset=2"]\n'
        'type = "xnu"\n'
        'path = "Payloads/kernel.macho"\n'
        'initrd = "Payloads/scratch-data.img"\n'
        f'args = "{cmdline}"\n'
        '[[entry]]\n'
        'id = "reset"\n'
        'title = "Restart"\n'
        'type = "action"\n'
        'action = "reset"\n'
        '[[entry]]\n'
        'id = "shutdown"\n'
        'title = "Power off"\n'
        'type = "action"\n'
        'action = "shutdown"\n'
    )
    (stage / 'EFI/UniXNU/unixnu.toml').write_text(unixnu_toml)
    for p in [stage, *stage.rglob('*')]:
        os.utime(p, (315532800, 315532800))

    # Calculate needed FAT size (total staged bytes + 16 MiB headroom, minimum 176 MiB)
    staged_bytes = sum(p.stat().st_size for p in stage.rglob('*') if p.is_file())
    size_mib = max(176, ((staged_bytes + 16 * 1024 * 1024) // (1024 * 1024) + 7) & ~7)
    fat_path = OUT / 'payload.img'
    payload.write_volume(stage, fat_path, 'CAIHONGESP', size_mib)
    print(f'Built FAT ESP {fat_path}: {fat_path.stat().st_size:,} bytes ({size_mib} MiB, staged {staged_bytes:,} B)')

    # Verify every file inside the FAT volume via mtype readback
    def mget(rel):
        return subprocess.check_output(['mtype', '-i', str(fat_path), '::/EFI/UniXNU/' + rel])

    cfg_read = tomllib.loads(mget('unixnu.toml').decode())
    assert cfg_read['boot']['default'] == 'xnu' and cfg_read['entry'][0]['args'] == cmdline
    for fn, src_p in (
        ('Payloads/kernel.macho', staged_kernel),
        ('Payloads/kernel.macho.adt', payloads / 'kernel.macho.adt'),
        ('Payloads/kernel.macho.trustcache', trust),
        ('Payloads/kernel.macho.gpuaddon', addon),
        ('Payloads/kernel.macho.vroot', ROOT_POLICIES),
        ('Payloads/scratch-data.img', DATA_SEED),
    ):
        assert shab(mget(fn)) == sha(src_p), f'FAT readback mismatch: {fn}'
    print('PASS: FAT ESP readback verified for all 7 files')

    # Pack Android boot.img using unixnu.bootimg (compiles BootShim + gzips UEFI + appends DTB + TianoCompress uefi-chunks FAT + verifies round-trip!)
    ctx = SimpleNamespace(board=board_cfg, work=work, tree=TREE)
    boot_out = OUT / 'boot.img'
    bootimg.build(ctx, UEFI, FD, DTB_BOOT, ramdisk=fat_path, output=boot_out)
    boot_report = json.loads((OUT / 'boot.json').read_text())

    # Extra verification: unpack ramdisk from boot.img, TianoDecompress, and verify SHA-256 == payload.img!
    raw_boot = boot_out.read_bytes()
    k_sz, _, r_sz, _, _, _, _, page = struct.unpack_from('<8I', raw_boot, 8)
    r_off = page * (1 + -(-k_sz // page))
    packed_rd = work / 'verify-rd.packed'
    decoded_rd = work / 'verify-rd.fat'
    packed_rd.write_bytes(raw_boot[r_off:r_off + r_sz])
    ramdisk.decode(packed_rd, decoded_rd, UEFI, TREE)
    assert sha(decoded_rd) == sha(fat_path), 'boot.img ramdisk round-trip FAT mismatch!'
    print(f'PASS: boot.img ramdisk round-trip decoded {decoded_rd.stat().st_size:,} B == payload.img!')

    payload_meta = {
        'volume': 'CAIHONGESP',
        'size_mib': size_mib,
        'payload_sha256': sha(fat_path),
        'kernel_sha256': sha(kernel_src),
        'payload_kernel_sha256': sha(staged_kernel),
        'adt_sha256': sha(payloads / 'kernel.macho.adt'),
        'trust_cache_sha256': sha(trust),
        'gpu_addon_sha256': sha(addon),
        'root_policies_sha256': sha(ROOT_POLICIES),
        'data_ramdisk_sha256': sha(DATA_SEED),
        'data_volume_uuid': seed_id,
        'os_volume_uuid': 'FFC8663E-1B08-4E9B-BB96-36CF5E4B4C59',
        'systemos_volume_uuid': 'CD8BF01E-24DC-46E7-A84F-BDA3BA20783B',
        'device_model': 'iPad16,5',
        'target_type': 'J720AP',
        'chip_id': '0x8132',
        'board_id': 12,
        'display_rotation': 270,
        'kernel_args': cmdline,
        'kernel_args_bytes': len(cmdline),
    }
    (OUT / 'payload.json').write_text(json.dumps(payload_meta, indent=2) + '\n')

    # Write final release manifest & SHA256SUMS (covering both boot.img and unixnu-root-22D82.simg)
    release_files = [
        'boot.img', 'boot.json', 'payload.img', 'payload.json',
        'kernel.macho', 'kernel.json', 'gpuaddon.bin', 'trustcache.bundle',
        'unixnu-root-22D82.simg', 'root.header', 'system-22D82.json',
    ]
    sums_lines = []
    manifest = {'device': 'OPD2404', 'os': 'iPadOS 18.3.2 (22D82)', 'target': 'iPad16,5 / J720AP',
                'arch': 'arm64e (native 16 KiB)', 'darwin': '24.3.0 / xnu-11215.81.4',
                'hardware_tested': False, 'files': {}}
    for fn in release_files:
        p = OUT / fn
        if p.is_file():
            if skip_simg and fn == 'unixnu-root-22D82.simg':
                continue
            # Use streaming file_digest for 11.7 GB sparse image
            with p.open('rb') as f:
                h = hashlib.file_digest(f, 'sha256').hexdigest()
            sums_lines.append(f'{h}  {fn}\n')
            manifest['files'][fn] = {'bytes': p.stat().st_size, 'sha256': h}
    (OUT / 'SHA256SUMS').write_text(''.join(sums_lines))
    (OUT / 'release-manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    shutil.rmtree(work, ignore_errors=True)
    print(f'SUCCESS: Packed {boot_out} ({boot_out.stat().st_size:,} B, sha256={boot_report["image_sha256"]})')


if __name__ == '__main__':
    main()
