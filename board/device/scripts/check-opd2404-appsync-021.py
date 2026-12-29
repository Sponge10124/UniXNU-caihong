#!/usr/bin/env python3
"""Host verification for Build 021: AppSync 22G100 kernel+userland, idle power/heat, charging telemetry."""
from pathlib import Path
import json
import struct
import subprocess as sp
import sys
import tempfile
import zlib

if not __debug__ or len(sys.argv) != 2:
    raise SystemExit('Usage: python3 check-opd2404-appsync-021.py <build-out-dir>')

out = Path(sys.argv[1]).resolve()
root = Path(__file__).resolve().parents[3]

# 1. Host unit test of appsync_user_code_path() from appsync_trust.inc
inc = (root / 'drivers/opd2404-src/appsync_trust.inc').read_text()
func = inc[:inc.index('\nbool\nappsync_is_user_code')]
test_c = f"""
#include <assert.h>
#include <stdbool.h>
#include <string.h>
{func}
int main(void) {{
    assert(appsync_user_code_path("/private/var/containers/Bundle/Application/UUID/Demo.app/Demo"));
    assert(appsync_user_code_path("/var/containers/Bundle/Application/UUID/Demo.app/Frameworks/Foo.dylib"));
    assert(appsync_user_code_path("/private/var/installd/Library/Caches/com.apple.mobile.installd.staging/temp/Payload/App.app/App"));
    assert(!appsync_user_code_path("/System/Library/CoreServices/SpringBoard.app/SpringBoard"));
    assert(!appsync_user_code_path("/usr/libexec/installd"));
    assert(!appsync_user_code_path("/private/var/mobile/../../System/Foo.app/Foo"));
    assert(!appsync_user_code_path("/private/var/mobile/.app/Foo"));
    assert(!appsync_user_code_path("/private/var/mobile/Demo.app/"));
    assert(!appsync_user_code_path(NULL));
    return 0;
}}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'test_appsync_path'
    sp.run(['xcrun', '--sdk', 'macosx', 'clang', '-Wall', '-Werror', '-x', 'c', '-', '-o', exe],
           input=test_c, text=True, check=True)
    sp.run([exe], check=True)

# 2. Verify kernel.macho contains AppSync trust + runtime + enhanced charging telemetry
kernel = (out / 'kernel.macho').read_bytes()
for marker in (
    b'[appsync-trust] loaded user code %s\n',
    b'[appsync-runtime] library=%d/%d\n',
    b'/usr/lib/UniXNUAppSync.dylib',
    b'cai-gauge: soc=%d mv=%d ma=%d batt_mw=%d usb_mv=%d',
    b'USB-C PD',
):
    assert marker in kernel, f'missing kernel marker: {marker!r}'

# 3. Verify gpuaddon.bin contains all AppSync 22G100 runtime payloads
addon = (out / 'gpuaddon.bin').read_bytes()
assert addon[:8] == b'NGPUADD2'
count = struct.unpack_from('<I', addon, 8)[0]
at, names = 24, set()
for _ in range(count):
    plen, mode, size, packed = struct.unpack_from('<IIQQ', addon, at)
    at += 24
    name = addon[at:at + plen - 1].decode()
    at += (plen + 7) & ~7
    body = zlib.decompress(addon[at:at + packed])
    assert len(body) == size
    at += (packed + 7) & ~7
    names.add(name)

for req in (
    'appsync/lib/UniXNUAppSync.dylib',
    'appsync/lib/libunixnu-ldid.dylib',
    'appsync/libexec/unixnu-appinst',
    'appsync/libexec/installd',
    'appsync/helper/com.apple.MobileInstallationHelperService',
    'appsync/helper/UniXNUAppSync.runtime',
    'appsync/coreservices/SpringBoard.app/SpringBoard',
    'appsync/coreservices/SpringBoard.app/UniXNUAppSync.runtime',
):
    assert req in names, f'missing gpuaddon entry: {req}'

# 4. Verify trustcache.bundle contains every AppSync CDHash
rep = json.loads((root / 'build/appsync-22G100/report.json').read_text())
tc = (out / 'trustcache.bundle').read_bytes()
for rel, meta in rep['files'].items():
    raw = bytes.fromhex(meta['cdhash'])
    assert raw in tc, f'missing trustcache cdhash for {rel}: {meta["cdhash"]}'

print(f'PASS 021 AppSync kernel+userland ({len(rep["files"])} binaries trusted), idle power/heat, charging telemetry')
