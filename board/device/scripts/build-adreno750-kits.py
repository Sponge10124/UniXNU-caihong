#!/usr/bin/env python3
"""Build the Adreno 750 ABI v2 kernel archive (libAdreno750.a) for caihong (SM8650).

Compiles the chip-agnostic ABI v2 core from drivers/Adreno740 (VM, Ring, Submit,
Publish, Preempt, UserClient, Pool, Memory, Smmu*, Timer, Irq, CpInit, Pwrup,
GpuContext with 192 KiB SQE+AQE buffer), ArmSmmu4K, AdrenoPM4, AdrenoFirmware,
and embeds caihong's four extracted SM8650 Adreno 750 firmware images.
"""
import hashlib
import json
import subprocess
import sys
from pathlib import Path

from kernel_target import TRIPLE

ROOT = Path(__file__).resolve().parents[1]
c_recipe = json.loads((ROOT / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/bsd/DEVELOPMENT/bsd_init.o.json').read_text().strip().rstrip(','))
cxx_recipe = json.loads((ROOT / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json').read_text().strip().rstrip(','))

out = ROOT / 'build/adreno740'
out.mkdir(parents=True, exist_ok=True)

import os
BOARD=Path(os.environ['UNIXNU_DEVICE'])/'package/board473'
PAD=Path(os.environ['UNIXNU_DEVICE']).parents[1]/'upstream/breezeczz-caihong/package'
assert (BOARD/'NativeAdrenoABI.h').is_file()
sources = sorted(p for p in (BOARD).glob('ArmSmmu4K*.c'))
sources += [
    ROOT / 'kits/AdrenoPM4/AdrenoPM4.c',
    ROOT / 'kits/AdrenoFirmware/AdrenoFirmware.c',
    ROOT / 'kits/AdrenoFirmware/AdrenoHfiVotes.c',
    ROOT / 'kits/Sm8550Platform/ShengGmuCommandDb.c',
    BOARD.parent/'ShengGmuVotes.c', BOARD/'PadHfiEncode.c',
]

# Compute trace build ID from Adreno740 driver sources.
trace_hash = hashlib.sha256()
for path in sorted((BOARD).glob('Native*')):
    if path.is_file():
        trace_hash.update(path.name.encode())
        trace_hash.update(path.read_bytes())
trace_id = trace_hash.hexdigest()[:16]
(out / 'gpu-trace-build.json').write_text(json.dumps({
    'source_sha256': trace_hash.hexdigest(),
    'trace_source_id': trace_id,
    'target': TRIPLE,
}, indent=2) + '\n')

# Exclude SM8550-specific ShengGmu wrappers and the staged NativeAdrenoAccelerator
# (built separately by build-adreno740-accelerator.py).
skip_cpp = {
    'NativeAdrenoClient.cpp',
    'NativeAdrenoService.cpp',
    'NativeAdrenoAccelerator.cpp',
    'NativeAdrenoGmuConfig.cpp',
    'NativeAdrenoGmuPlatform.cpp',
    'NativeAdrenoGmuService.cpp',
    'NativeAdrenoKernelTime.cpp',
}
sources += sorted(
    p for p in (BOARD).glob('NativeAdreno*.cpp')
    if p.name not in skip_cpp
)

objects = []
for source in sources:
    recipe = c_recipe if source.suffix == '.c' else cxx_recipe
    obj = out / (source.stem + ('.kit.o' if source.suffix == '.c' else '.o'))
    command, i = [], 0
    while i < len(recipe['arguments']):
        value = recipe['arguments'][i]
        if value == recipe['file']:
            command.append(str(source))
        elif value == '-o':
            command += ['-o', str(obj)]
            i += 1
        elif value in ('-MF', '-MJ'):
            i += 1
        elif value == '-Xclang' and recipe['arguments'][i + 1].startswith('-W'):
            i += 1
        elif not value.startswith('-W') and value not in ('-MD', '-MP'):
            command.append(value)
        i += 1
    command += [
        '-I', str(ROOT / 'kits/AdrenoFirmware'), '-I', str(ROOT/'kits/Sm8550Platform'),
        '-I', str(ROOT / 'kits/AdrenoPM4'), '-I',str(PAD),
        '-I', str(BOARD),
        '-I', str(ROOT / '.cache/xnu-work/osfmk'),
        '-I', str(BOARD),
        '-DNATIVE_GPU_BUILD_ID=0x' + trace_id + 'ULL',
        '-DNATIVE_ADRENO_SQE_BYTES=0x30000',
        '-Wall', '-Wextra', '-Werror',
        '-Wno-unused-parameter', '-Wno-incompatible-sysroot',
        '-Wno-c99-designator', '-Wno-reorder-init-list',
        '-Wno-deprecated-enum-enum-conversion',
        '-Wno-unnecessary-virtual-specifier',
    ]
    if source.stem in ('NativeAdrenoGmuContext','NativeAdrenoFirmware','NativeAdrenoGpuContext','ArmSmmu4KProgram','NativeAdrenoCpInit','NativeAdrenoKernelTime'):
        command.append('-Oz')
    result = subprocess.run(command, cwd=recipe['directory'], capture_output=True, text=True)
    if result.returncode:
        sys.exit(str(source) + ':\n' + result.stderr[-2500:])
    objects.append(obj)

# Embed caihong's four extracted SM8650 Adreno 750 firmware blobs (split across
# __DATA_CONST / __DATA / __TEXT to fit 22G100's fixed fileset segment windows).
_dev = Path(os.environ['UNIXNU_DEVICE']).resolve()
fw_dir = _dev.parents[1] / 'firmware/adreno' if (_dev.parents[1] / 'firmware/adreno').is_dir() else _dev.parent / 'firmware/adreno'
embedded = [
    ('_native_adreno_firmware_image', 'gmu_gen70900.bin', '__DATA_CONST,__const'),
    ('_native_adreno_sqe_firmware_image', 'gen70900_sqe.fw', '__DATA_CONST,__const'),
    ('_native_adreno_aqe_firmware_image', 'gen70900_aqe.fw', '__DATA,__data'),
    ('_native_adreno_zap_image', 'gen70900_zap.mbn', '__TEXT,__const'),
]
assembly = []
for label, filename, section in embedded:
    path = fw_dir / filename
    if not path.is_file() or path.stat().st_size == 0:
        sys.exit(f'Adreno 750 firmware missing: {path}')
    assembly += [
        '.section ' + section,
        '.p2align 12',
        '.globl ' + label,
        label + ':',
        '.incbin ' + json.dumps(str(path)),
        label + '_end:',
        '.p2align 3',
        '.globl ' + label + '_size',
        label + '_size:',
        '.quad ' + label + '_end-' + label,
    ]
(out / 'firmware.S').write_text('\n'.join(assembly) + '\n')
subprocess.run(
    ['xcrun', 'clang', '-target', TRIPLE, '-Wno-incompatible-sysroot', '-c',
     str(out / 'firmware.S'), '-o', str(out / 'firmware.o')],
    check=True,
)
objects.append(out / 'firmware.o')

archive = out / 'libAdreno740.a'
if archive.exists():
    archive.unlink()
subprocess.run(['xcrun', 'ar', 'rcs', str(archive), *[str(o) for o in objects]], check=True)
print(f'Built {archive} ({len(objects)} objects)')
