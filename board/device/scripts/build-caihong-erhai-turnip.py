#!/usr/bin/env python3
"""Build Erhai's pinned Turnip for the Caihong iPadOS 27 Metal bundle."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import runpy
import shutil
import subprocess
import sys
import tomllib

DEVICE = Path(__file__).resolve().parents[1]
CORE = DEVICE.parent / 'UniXNU'
DONOR = DEVICE.parent / 'ref/onepluspad-2pro-macos'
RUNTIME = CORE / 'out/caihong/ipados-27.0.1-24A446/caihong_ipados27'
TREE = RUNTIME / 'tree'
WORK = DEVICE / 'out/erhai-gpu-work'
OUT = DEVICE / 'out/erhai-turnip-bundle'
MESA = WORK / 'mesa'
BUILD = WORK / 'build'
DONOR_REV = '50d5355ed9f69f7c539806ac1d28bec8fe44ea32'


def run(*args, **kwargs):
    subprocess.run(args, check=True, **kwargs)


def read(*args):
    return subprocess.check_output(args, text=True).strip()


def setup_sources():
    mesa_rev = tomllib.loads((DONOR / 'pins/kernel-build.lock.toml').read_text())['mesa']['commit']
    if read('git', '-C', DONOR, 'rev-parse', 'HEAD') != DONOR_REV:
        raise SystemExit('Unexpected Erhai revision')
    if read('git', '-C', MESA, 'rev-parse', 'HEAD') != mesa_rev:
        raise SystemExit(f'Expected Mesa at {mesa_rev}')
    patches = sorted((DONOR / 'userland/turnip/patches').glob('*.patch'))
    patches.extend(DEVICE / 'package/erhai-turnip' / name for name in
                   ('caihong-iokit.patch', 'caihong-calibrated-timestamps.patch'))
    digest = hashlib.sha256(mesa_rev.encode())
    for path in patches:
        digest.update(path.read_bytes())
    key = digest.hexdigest()
    stamp = WORK / 'patches.sha256'
    if stamp.is_file() and stamp.read_text() == key:
        return key
    if read('git', '-C', MESA, 'status', '--porcelain'):
        raise SystemExit('The Erhai Mesa checkout must be clean before applying the patch series')
    for path in patches:
        run('patch', '--batch', '--forward', '--fuzz=0', '-s', '-p1', '-d', MESA, '-i', path)
    stamp.write_text(key)
    return key


def compile_turnip(key, configure_only):
    env = dict(os.environ)
    env['PATH'] = ':'.join(str(TREE / path) for path in
                           ('.cache/mesa-venv/bin', '.cache/mesa-tools/bin')) + ':' + env['PATH']
    options = ('gallium-drivers= vulkan-drivers=freedreno freedreno-kmds=darwin platforms=macos '
               'glx=disabled egl=disabled gbm=disabled opengl=false gles1=disabled gles2=disabled '
               'llvm=disabled shared-glapi=disabled xmlconfig=disabled shader-cache=enabled '
               'tools= build-tests=false video-codecs= vulkan-layers= libunwind=disabled '
               'lmsensors=disabled valgrind=disabled expat=disabled zstd=disabled '
               'buildtype=release b_ndebug=true').split()
    cross = TREE / 'build/mesa-tu-ios27.cross'
    abi = DONOR / 'drivers/soc/gpu/Sm8750Gpu/adreno830'
    run('meson', 'setup', '--reconfigure' if (BUILD / 'build.ninja').exists() else '--wrap-mode=nodownload',
        BUILD, MESA, '--cross-file', cross, *('-D' + option for option in options),
        '-Dtu-darwin-abi-dir=' + str(abi), '-Dtu-builtin-source-id=' + key,
        '-Dtu-build-id=' + key[:40], env=env)
    if not configure_only:
        run('ninja', '-C', BUILD, 'src/freedreno/vulkan/libvulkan_freedreno.dylib', env=env)


def package(key, plugin=TREE / 'build/adreno-metal-plugin27/NativeAdrenoMetal.bundle', out=OUT, *, replace_turnip=True):
    bundle = out / 'NativeAdrenoMetal.bundle'
    shutil.copytree(plugin, bundle, dirs_exist_ok=True)
    library = bundle / 'libvulkan_freedreno.dylib'
    if replace_turnip:
        shutil.copy2(BUILD / 'src/freedreno/vulkan' / library.name, library)
    load_commands = read('xcrun', 'vtool', '-show-build', library)
    if not re.search(r'platform\s+IOS\b', load_commands) or 'arm64e' not in read('file', library):
        raise SystemExit('Expected an iOS arm64e Turnip library')
    symbols = read('nm', '-gU', library)
    for name in ('vk_icdGetInstanceProcAddr', 'vk_icdNegotiateLoaderICDInterfaceVersion'):
        if not re.search(rf'\b_{name}$', symbols, re.M):
            raise SystemExit(f'Turnip is missing {name}')
    metadata = bundle / 'gpu-build.json'
    identity = json.loads(metadata.read_text())
    identity.update({
        'target': 'ios27', 'turnip_donor': DONOR_REV, 'turnip_source_sha256': key,
    })
    metadata.write_text(json.dumps(identity, indent=2) + '\n')
    for path in (library, bundle):
        run('codesign', '--force', '--sign', '-', '--pagesize', '4096', '--timestamp=none', path)
        run('codesign', '--verify', '--strict', path)
    scripts = CORE / 'scripts'
    run(sys.executable, scripts / 'addon-add-dir.py', RUNTIME / 'runtime/gpuaddon.bin',
        out / 'gpuaddon.bin', 'addons/NativeAdrenoMetal.bundle', bundle)
    entries = runpy.run_path(str(scripts / 'addon-add-dir.py'))['read'](out / 'gpuaddon.bin')
    if any(name.startswith('addons/NativeAdrenoMetal.bundle/') and
           (name.endswith('libannibaleair.dylib') or name.endswith('libsnapmetal.dylib'))
           for name, _, _ in entries):
        raise SystemExit('The base addon contains another Metal backend')
    hashes = []
    for path in (bundle / 'NativeAdrenoMetal', library):
        info = subprocess.check_output(['codesign', '-dv', '--verbose=4', path], stderr=subprocess.STDOUT)
        hashes.append(re.search(rb'^CDHash=([a-f0-9]{40})$', info, re.M)[1].decode())
    run(sys.executable, scripts / 'trust-append-module.py', RUNTIME / 'runtime/owner-trust.bundle',
        out / 'owner-trust.bundle', *hashes)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--configure-only', action='store_true')
    args = parser.parse_args()
    key = setup_sources()
    compile_turnip(key, args.configure_only)
    if not args.configure_only:
        package(key)


if __name__ == '__main__':
    main()
