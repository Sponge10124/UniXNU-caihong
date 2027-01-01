#!/usr/bin/env python3
"""Stage 22G100 ADT, FAT ESP payload (CAIHONGESP), uefi-chunks compressed ramdisk,
and final Android boot.img for OPD2404 (OnePlus Pad Pro / SM8650) targeting iPadOS 18.6.2 (22G100).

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
def _find_fw(*candidates):
    for rel in candidates:
        p = WORKSPACE / rel
        if p.exists():
            return p
    return WORKSPACE / candidates[0]
def _resolve_chip_id() -> str:
    env_id = os.environ.get('UNIXNU_UNIQUE_CHIP_ID', '').strip()
    if env_id:
        return env_id
    p = WORKSPACE / 'board/hardware-info/chip-id'
    if p.is_file():
        return p.read_text().strip()
    return '00000001'
def _resolve_mac(env_name: str, salt: bytes, chip_id: str) -> bytes:
    raw = os.environ.get(env_name, '').strip().replace(':', '').replace('-', '')
    if raw:
        b = bytes.fromhex(raw)
        if len(b) != 6:
            raise SystemExit(f'{env_name} must be 6 bytes (12 hex chars)')
        return b
    digest = bytearray(hashlib.sha256(salt + chip_id.encode()).digest()[:6])
    digest[0] = (digest[0] | 0x02) & 0xfe  # locally-administered unicast MAC
    return bytes(digest)
TREE = WORKSPACE / 'build/unixnu-out/caihong/ipados-18.6.2-22G100/opd2404_ipados18/tree'
OUT = WORKSPACE / 'build/release-22G100'
UEFI = WORKSPACE / 'board/uefi'
FD = _find_fw('firmware/uefi/SILICIUM_UEFI.fd', 'board/firmware/SILICIUM_UEFI.fd')
DTB_BOOT = _find_fw('firmware/uefi/caihong.dtb', 'board/firmware/caihong.dtb')
DTS_HW = WORKSPACE / 'board/device/dts/caihong.dts'
DATA_SEED = OUT / 'data-22G100.dbr'
ROOT_POLICIES = TREE / 'build/sheng-source-storage/root-policies.bin'
SENSOR_REG = TREE / 'build/native-legacy-display/sensor-registry.bin'
CHIP_ID = _resolve_chip_id()

# Put staged TianoCompress on PATH
os.environ['PATH'] = f"{WORKSPACE / 'build/tools'}:{os.environ.get('PATH', '')}"

sys.path.insert(0, str(WORKSPACE / 'upstream/UniXNU/scripts'))
from unixnu import bootimg, devicetree, payload, ramdisk, runtime


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def shab(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def encode_syscfg_v2(entries: list[tuple[bytes, bytes]]) -> bytes:
    """Build a valid Apple SysCfg v2 ('SCfg') binary blob with 20-byte inline entries."""
    total = 24 + 20 * len(entries)
    out = bytearray(struct.pack('<6I', 0x53436667, total, total, 0x00020000, 0, len(entries)))
    for tag, val in entries:
        assert len(tag) == 4 and len(val) <= 16, (tag, len(val))
        tag_u32 = int.from_bytes(tag, 'big')
        out += struct.pack('<I', tag_u32) + val.ljust(16, b'\x00')
    return bytes(out)


def main():
    minimal = '--minimal' in sys.argv
    core_ipados = '--core-ipados' in sys.argv
    integrated_panel = '--integrated-panel' in sys.argv
    copy_panel = '--copy-panel' in sys.argv
    if copy_panel and (minimal or integrated_panel):
        raise SystemExit('--copy-panel cannot be combined with --integrated-panel or --minimal')
    if integrated_panel and (not core_ipados or minimal):
        raise SystemExit('--integrated-panel is for the core iPadOS profile only')
    panel = integrated_panel or (not minimal and not core_ipados and not copy_panel)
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
    prebuilt_hw = OUT / 'prebuilt-hardware.dtb'
    if prebuilt_hw.is_file() and not shutil.which('dtc'):
        print('LOCAL: using prebuilt hardware.dtb (dtc unavailable)')
        shutil.copyfile(prebuilt_hw, hw_dtb)
    else:
        subprocess.run(['dtc', '-I', 'dts', '-O', 'dtb', '-o', str(hw_dtb), str(DTS_HW)], check=True)

    # Build Apple SysCfg v2 blob so MobileGestalt / lockdownd / diagnostics populate full device details
    # without the 5-second AppleDiagnosticDataAccessReadOnly stall.
    # Device identity from env (OPD_WIFI_MAC / OPD_BT_MAC / OPD_SERIAL_NUMBER) or derived from UNIXNU_UNIQUE_CHIP_ID
    serial_num = os.environ.get('OPD_SERIAL_NUMBER', 'OPD240400001').strip()[:16]
    wifi_mac = _resolve_mac('OPD_WIFI_MAC', b'opd2404-wifi-', CHIP_ID)
    bt_mac = _resolve_mac('OPD_BT_MAC', b'opd2404-bt-', CHIP_ID)
    # DClr v2: version 2.0, black front glass (#3b3b3c), Space Gray enclosure (#6b696e)
    dclr_space_gray = struct.pack('<HHBBBBBBBB4x', 2, 0, 0x3c, 0x3b, 0x3b, 0x00, 0x6e, 0x69, 0x6b, 0x00)
    bt_fw_dir = _find_fw('firmware/bluetooth', 'board/radio-firmware/radio-firmware/bluetooth')
    bt_rampatch = (bt_fw_dir / 'hmtbtfw20.tlv').read_bytes()
    bt_nvm = (bt_fw_dir / 'hmtnv20.bin').read_bytes()
    syscfg_blob = encode_syscfg_v2([
        (b'SrNm', serial_num.encode('ascii')),
        (b'Mod#', b'MH5P4'),
        (b'Regn', b'CH/A'),
        (b'RMd#', b'A3461'),
        (b'MLB#', b'F8Y609100OPD2404'),
        (b'WMac', wifi_mac),
        (b'BMac', bt_mac),
        (b'DClr', dclr_space_gray),
        (b'LCM#', b'OPD2404CSOT3000'),
        (b'CGSp', b'OPD2404GLASS001'),
        (b'NSrN', b'OPD2404UFS512G0'),
        (b'Vibe', b'OPD2404HAPTIC01'),
    ])

    # The runtime model is iPad16,5 / J720AP. Preserve existing product strings.
    board_cfg = {
        'payload': {
            'dram_size': '0x80000000',
            'adt': {
                'chip_id': '8132',
                'owned_memory_size': '0x130000000',
                'packed_data_ramdisk': True,
                'persistent_data': True,
                'unique_chip_id': 'required',
                'root_match_volume_uuid': 'CD7FC850-B3EC-4738-983F-1631D0CF88B4',
            },
        },
        'adt': {
            'root': {
                'string': {
                    'model': 'iPad16,5',
                    'target-type': 'J720',
                    'target-sub-type': 'J720AP',
                    'compatible': 'J720AP',
                    'serial-number': serial_num,
                    'mlb-serial-number': 'F8Y609100OPD2404',
                    'model-number': 'MH5P4',
                    'region-info': 'CH/A',
                    'regulatory-model-number': 'A3461',
                },
            },
            'chosen': {
                'string': {
                    'osenvironment': 'main',
                    'crypto-hash-method': 'sha2-384',
                    'mlb-serial-number': 'F8Y609100OPD2404',
                    'model-number': 'MH5P4',
                    'region-info': 'CH/A',
                    'regulatory-model-number': 'A3461',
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
                    'syscfg-v2-data': syscfg_blob.hex(),
                    'mac-address-wifi0': wifi_mac.hex(),
                    'mac-address-bluetooth0': bt_mac.hex(),
                    'opd2404-bt-rampatch': bt_rampatch.hex(),
                    'opd2404-bt-nvm': bt_nvm.hex(),
                },
            },
            'product': {
                'string': {
                    'model': 'J720AP',
                    'product-name': 'iPad Air 13-inch (M4)',
                    'product-description': 'iPad Air 13-inch (M4)',
                    'product-soc-name': 'Apple M4',
                    'model-number': 'MH5P4',
                    'region-info': 'CH/A',
                    'regulatory-model-number': 'A3461',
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
                    'display-corner-radius': 0x100000028,
                },
            },
            'defaults': {
                'u32': {
                    'opd2404-panel-120hz': int(panel),
                    'opd2404-dpu-vblank': int(panel),
                    'opd2404-dpu-scanout': 2 if panel else 0,
                    'opd2404-wifi-pcie': 0 if (minimal or core_ipados) else 4,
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

    if '--j720-platform-name' in sys.argv:
        # On this board no iBoot stage populates the empty Apple platform
        # field. Use the existing guest model's AP identifier, without
        # changing compatible strings, the hardware nodes or GPU features.
        board_cfg['adt']['root']['string']['platform-name'] = 't8132'
    if '--j720-services' in sys.argv:
        from opd2404_product import product
        board_cfg['adt']['product'].update(product(
            board_identity='--opd-board-identity' in sys.argv,
            j522_product_id='--j522-product-id' in sys.argv,
        ))
    adt_bytes = bytearray(devicetree.generate(
        hw_dtb, board_cfg,
        unique_chip_id=CHIP_ID,
        data=True, trust=True, addon=True, root_policies=True,
    ))
    # Inject /arm-io/bluetooth node (WCN7850 UART H4 Skywalk encoding=1, 3 Mbps, real BD_ADDR)
    def _inject_bt_node(buf: bytearray):
        nodes = {}
        def walk(start, parent):
            cnt, children = struct.unpack_from('<II', buf, start)
            pos = start + 8
            props = {}
            for _ in range(cnt):
                k, ln = struct.unpack_from('<32sI', buf, pos)
                ln &= 0x7fffffff
                pos += 36
                props[k.rstrip(b'\0').decode()] = (pos, ln)
                pos += (ln + 3) & ~3
            off, ln = props['name']
            nm = bytes(buf[off:off + ln]).rstrip(b'\0').decode()
            path = (*parent, nm) if parent or nm != 'device-tree' else ()
            pend = pos
            for _ in range(children):
                pos = walk(pos, path)
            if len(path) <= 3:
                nodes[path] = (start, pend, pos, props)
            return pos
        assert walk(0, ()) == len(buf), 'ADT walk mismatch'
        bus = next((n for p, n in nodes.items() if p and p[-1] == 'arm-io'), None)
        assert bus is not None, 'Missing /arm-io in ADT'
        bt_props = {
            'name': b'bluetooth\0',
            'compatible': b'qcom,wcn7850-bt\0',
            'device_type': b'bluetooth\0',
            'transport-encoding': struct.pack('<I', 1),
            'transport-speed': struct.pack('<I', 3000000),
            'local-mac-address': bt_mac,
        }
        pack_p = lambda k, v: struct.pack('<32sI', k.encode(), len(v)) + v + bytes(-len(v) % 4)
        node_blob = struct.pack('<II', len(bt_props), 0) + b''.join(pack_p(k, v) for k, v in bt_props.items())
        children = struct.unpack_from('<I', buf, bus[0] + 4)[0]
        struct.pack_into('<I', buf, bus[0] + 4, children + 1)
        buf[bus[2]:bus[2]] = node_blob
    _inject_bt_node(adt_bytes)
    adt_bytes = bytes(adt_bytes)
    if '--j720-platform-name' in sys.argv:
        from opd2404_product import walk
        nodes = dict(walk(adt_bytes))
        if (nodes[''][-1]['model'] != b'iPad16,5\0' or
                nodes['/chosen'][-1]['chip-id'] != struct.pack('<I', 0x8132) or
                nodes[''][-1]['platform-name'] != b't8132\0'):
            raise ValueError("Incorrect guest hardware platform for 22G100")
    assert b'iPad16,5' in adt_bytes and b'J720AP' in adt_bytes and b'qcom,wcn7850-bt' in adt_bytes
    print(f'Generated 22G100 iPad16,5 (J720AP) ADT (+WCN7850 BT): {len(adt_bytes):,} bytes')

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
            'debug=0x14e', 'kt_fixed_zones=120', '-no_slto_panic',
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
            'usb=1', 'adsp=2', 'battery=1', 'usb-sdp-ma=3000', 'charge-auth=0',
            'cai-audio=1', 'cai-bl=1', 'cai-sns=1', 'cai-bt=1', 'bluetooth=1', 'wifi=5', 'cai-wlan-prep=1', 'cai-wlan-passive=1',
            'opd2404-cpufreq=4', 'no-lc=1',
            'gpu-power=9', 'gpu-metal=1', 'fb-bgra=1', 'fb-half=2',
            'gpu-dcvs=1', 'gpu-addon=1', 'ca-free-wakeup=1',
            'smp=1', 'armcpu-edge=1', 'armcpu-spi-ipi=1', 'armcpu-self-ipi=1',
            'ml-timeout-lock-panic-scale=40', 'data-persist=2', 'data-fua=1',
            *(['data-reset=1'] if data_reset else []),
            'vsync=60' if copy_panel else 'vsync=120', 'vsync-fixed=1', 'disable-watchdogd=1', 'lite=1', 'log=0',
        ]
    if '--data-first' in sys.argv:
        if minimal or core_ipados or data_reset:
            raise SystemExit('--data-first requires an ordinary persistent boot')
        kernel_args.append('data-first=1')
    if '--rtc-anchor' in sys.argv:
        counter, utc = map(int, sys.argv[sys.argv.index('--rtc-anchor') + 1].split(','))
        if not (0 < counter < utc <= 0xffffffff and utc >= 1672531200):
            raise SystemExit('Expected a verified board counter and UTC seconds')
        kernel_args.extend([f'rtc-ref={counter}', f'rtc-utc={utc}'])
    cmdline = payload.check_args(kernel_args)
    print(f'Kernel args ({len(cmdline)}/1000 B): {cmdline}')

    # Stage EFI/UniXNU/Payloads/
    stage = work / 'stage'
    payloads = stage / 'EFI/UniXNU/Payloads'
    payloads.mkdir(parents=True)
    staged_kernel = payloads / 'kernel.macho'
    shutil.copyfile(kernel_src, staged_kernel)

    # Patch panic screen entry probe + re-seal corecrypto POST HMAC on the MH_FILESET com.apple.kernel
    env_seal = dict(os.environ, UNIXNU_XNU_ARCH='arm64e', UNIXNU_IOS_VERSION='18.6', UNIXNU_UEFI=str(UEFI))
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
        'title = "iPadOS 18.6.2 (22G100)"\n'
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
    if shutil.which('mformat') and shutil.which('mcopy'):
        payload.write_volume(stage, fat_path, 'CAIHONGESP', size_mib)
    else:
        print('LOCAL: mtools unavailable, using pure-Python FAT32 builder')
        sys.path.insert(0, str(WORKSPACE / 'tools/arb-compat'))
        import fatbuild
        fatbuild.build_fat(stage, fat_path, 'CAIHONGESP', size_mib)
    print(f'Built FAT ESP {fat_path}: {fat_path.stat().st_size:,} bytes ({size_mib} MiB, staged {staged_bytes:,} B)')

    if shutil.which('mtype'):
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
    else:
        print('LOCAL: mtype unavailable; skipping mtools FAT readback')

    # Pack Android boot.img using unixnu.bootimg (compiles BootShim + gzips UEFI + appends DTB + TianoCompress uefi-chunks FAT + verifies round-trip!)
    ctx = SimpleNamespace(board=board_cfg, work=work, tree=TREE)
    boot_out = OUT / 'boot.img'
    bootimg.build(ctx, UEFI, FD, DTB_BOOT, ramdisk=fat_path, output=boot_out)
    boot_report = json.loads((OUT / 'boot.json').read_text())

    # Extra verification: unpack ramdisk from boot.img, TianoDecompress, and verify SHA-256 == payload.img!
    raw_boot = boot_out.read_bytes()
    page = 4096
    hv = struct.unpack_from('<I', raw_boot, 40)[0]
    if hv >= 3:
        k_sz, r_sz, _, hdr_sz = struct.unpack_from('<4I', raw_boot, 8)
        r_off = page * max(1, -(-hdr_sz // page)) + page * (-(-k_sz // page))
    else:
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
        'os_volume_uuid': 'CD7FC850-B3EC-4738-983F-1631D0CF88B4',
        'systemos_volume_uuid': 'BC2BD014-997F-4773-A3C2-E6D4430ABED6',
        'device_model': 'iPad16,5',
        'target_type': 'J720AP',
        'chip_id': '0x8132',
        'board_id': 12,
        'display_rotation': 270,
        'kernel_args': cmdline,
        'kernel_args_bytes': len(cmdline),
    }
    (OUT / 'payload.json').write_text(json.dumps(payload_meta, indent=2) + '\n')

    # Write final release manifest & SHA256SUMS (covering both boot.img and userdata-root-22G100.simg)
    release_files = [
        'boot.img', 'boot.json', 'payload.img', 'payload.json',
        'kernel.macho', 'kernel.json', 'gpuaddon.bin', 'trustcache.bundle',
        'userdata-root-22G100.simg', 'root.header', 'system-22G100.json',
    ]
    sums_lines = []
    manifest = {'device': 'OPD2404', 'os': 'iPadOS 18.6.2 (22G100)', 'target': 'iPad16,5 / J720AP',
                'arch': 'arm64e (native 16 KiB)', 'darwin': '24.6.0 / xnu-11417.140.69',
                'hardware_tested': False, 'files': {}}
    for fn in release_files:
        p = OUT / fn
        if p.is_file():
            if skip_simg and fn == 'userdata-root-22G100.simg':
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
