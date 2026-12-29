"""Rebuild the Caihong handoff against the staged AnnibaleMetal objects and Mesa library."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

device = Path(__file__).resolve().parents[1]
root = device.parent / 'UniXNU'
work = device / 'out/annibalemetal-work'
base = device / 'out/annibalemetal-bundle'
out = device / 'out/annibale-v22-bundle'
stage = out / 'addon-staging/addons'
bundle = stage / 'NativeAdrenoMetal.bundle'
exe = bundle / 'NativeAdrenoMetal'
air = bundle / 'libannibaleair.dylib'
bundle.mkdir(parents=True, exist_ok=True)
for f in [bundle / 'Info.plist', stage / 'NativeAdrenoMetal.clients', stage / 'NativeAdrenoMetal.publish']:
    shutil.copy2(base / f.relative_to(out), f)

def run(*args):
    subprocess.run(args, check=True)

target = 'src/gallium/drivers/freedreno/libannibaleair.dylib'
mesa = work / 'mesa-26.2.5'
usage_patch = device / 'package/annibalemetal/mesa-backboard-usage.patch'
if 'known |= 0x10000u;' not in (mesa / 'src/compiler/air/air_metal_allocation.inc').read_text():
    run('patch', '-f', '-d', mesa, '-p1', '-i', usage_patch)
if 'Only count pixels' not in (mesa / 'src/compiler/air/air_metal_texture.inc').read_text():
    run('patch', '-f', '-d', mesa, '-p1', '-i', device / 'package/annibalemetal/mesa-icon-readback.patch')
if 'v22 download=' not in (mesa / 'src/compiler/air/air_metal_texture.inc').read_text():
    run('patch', '-f', '-d', mesa, '-p1', '-i', device / 'package/annibalemetal/mesa-icon-direction.patch')
run('ninja', '-C', work / 'build-air', target)
shutil.copy2(work / 'build-air' / target, air)
run('install_name_tool', '-id', '@loader_path/libannibaleair.dylib', air)
run('codesign', '--force', '--sign', '-', '--pagesize', '4096', '--timestamp=none', air)
cc = ['xcrun', '-sdk', 'iphoneos', 'clang++', '-arch', 'arm64e', '-miphoneos-version-min=26.0']
drawable = out / 'annibaledrawable.m'
run('patch', '-s', '-o', drawable, work / 'driver/annibaledrawable.m',
    device / 'package/annibalemetal/drawable.patch')
run('xcrun', '-sdk', 'iphoneos', 'clang', '-arch', 'arm64e', '-miphoneos-version-min=26.0',
    '-O2', '-fblocks', '-I', work / 'driver', '-c', drawable, '-o', out / 'annibaledrawable.o')
entry = out / 'caihong_entry.o'
run(*cc, '-std=c++17', '-O2', '-fobjc-arc', '-I', root / 'drivers/GopFramebuffer',
    '-c', device / 'package/annibalemetal/caihong_entry.mm', '-o', entry)
run(*cc, '-bundle', '-o', exe, work / 'annibalemetal.o', out / 'annibaledrawable.o', entry,
    '-framework', 'Foundation', '-framework', 'CoreFoundation', '-framework', 'IOKit',
    '-framework', 'Metal', '-framework', 'IOSurface', '-lobjc')
run('codesign', '--force', '--sign', '-', '--pagesize', '4096', '--timestamp=none', bundle)
hashes = []
for binary in (exe, air):
    run('codesign', '--verify', '--strict', binary)
    info = subprocess.check_output(['codesign', '-dv', '--verbose=4', binary], stderr=subprocess.STDOUT)
    hashes.append(re.search(rb'^CDHash=([a-f0-9]{40})$', info, re.M)[1].decode())
scripts = root / 'scripts'
ipsw = root / 'out/ipsw/24A446'
apple = out / 'apple-trust.bundle'
run(sys.executable, scripts / 'bundle-ipsw-trust.py', apple, ipsw / '043-68950-668.dmg.aea.trustcache',
    ipsw / '043-69086-713.dmg.aea.trustcache', ipsw / '043-69297-793.dmg.trustcache')
run(sys.executable, scripts / 'trust-append-module.py', apple, out / 'owner-trust.bundle', *hashes)
run(sys.executable, scripts / 'addon-add-dir.py', base / 'gpuaddon.bin', out / 'gpuaddon.bin', 'addons', stage)
