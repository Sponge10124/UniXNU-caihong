#!/usr/bin/env python3
"""Build the 22G100 (iPadOS 18.6.2) AppSync adapter for all user applications.

Uses drivers/appsync-src/{AppSync.m,Signing.m,appinst.m,macho.py,ldid-library.cpp}
compiled for arm64e-apple-ios18.6 (omitting BacklightMode.m since 22G100 uses native
PadBacklight) and patches 22G100's installd, MobileInstallationHelperService, and
SpringBoard extracted read-only from build/ipsw/22G100/043-18695-102.dmg.
"""
import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request

WORKSPACE = Path(__file__).resolve().parents[3]
APPSYNC_SRC = WORKSPACE / 'drivers/appsync-src'
sys.path.insert(0, str(APPSYNC_SRC))
from macho import add_dylib  # noqa: E402

DYLIB = '/usr/lib/UniXNUAppSync.dylib'
SIGNER_LIB = 'libunixnu-ldid.dylib'
SIGNER_INSTALL_NAME = '/usr/lib/' + SIGNER_LIB
SIGNER_EXPORT = '_unixnu_ldid_sign_bundle'
TARGET = 'arm64e-apple-ios18.6'

HELPER = ('System/Library/PrivateFrameworks/MobileInstallation.framework/XPCServices/'
          'com.apple.MobileInstallationHelperService.xpc')
SPRINGBOARD = 'System/Library/CoreServices/SpringBoard.app'
SPRINGBOARD_COPY = 'coreservices/SpringBoard.app'

PINS_22G100 = {
    'usr/libexec/installd': (
        'libexec/installd',
        '6f2c7365d03fadcb15cf71304217e656a47f968fccf7def6777fb4a4574c52d4',
    ),
    HELPER + '/com.apple.MobileInstallationHelperService': (
        'helper/com.apple.MobileInstallationHelperService',
        '582c5596fa4ee45182fa2738ec75db9f9cab4dba13ad48c8acd92100254e3db1',
    ),
    SPRINGBOARD + '/SpringBoard': (
        'coreservices/SpringBoard.app/SpringBoard',
        '0b93f1aa95c67bd2814c5c66f8cb16aae966331098b2954d98aff1ad9389fc70',
    ),
}
MACHO = (b'\xcf\xfa\xed\xfe', b'\xca\xfe\xba\xbe', b'\xca\xfe\xba\xbf')
SOURCES = json.loads((APPSYNC_SRC / 'signer-sources.json').read_text())

OPENSSL_CONFIG = '''my %targets = (
    "unixnu-ios" => {
        inherit_from     => [ "ios-common" ],
        cflags           => add("-fno-common"),
        lib_cppflags     => add("-DL_ENDIAN"),
        bn_ops           => "SIXTY_FOUR_BIT_LONG RC4_CHAR",
    },
);
'''


def run(*args, capture=False, **kw):
    return subprocess.run([str(a) for a in args], check=True,
                          capture_output=capture, text=capture, **kw)


def sha(path: Path) -> str:
    h = hashlib.sha256()
    with path.open('rb') as fp:
        for chunk in iter(lambda: fp.read(1024 * 1024), b''):
            h.update(chunk)
    return h.hexdigest()


def details(path: Path) -> dict:
    out = run('codesign', '-d', '--verbose=4', path, capture=True).stderr
    return {name: re.search(r'^' + key + r'=(.+)$', out, re.M)[1]
            for name, key in (('cdhash', 'CDHash'), ('identifier', 'Identifier'))}


def entitlements(path: Path) -> dict:
    out = run('codesign', '-d', '--entitlements', ':-', path, capture=True).stdout
    return plistlib.loads(out.encode()) if out.strip() else {}


def sign(path: Path, identifier=None, entitlement_file=None):
    opts = ['--identifier', identifier] if identifier else ['--preserve-metadata=identifier,entitlements,flags']
    if entitlement_file:
        opts += ['--entitlements', str(entitlement_file)]
    run('codesign', '--force', '--sign', '-', '--pagesize', '4096', '--digest-algorithm', 'sha256', *opts, path)
    run('codesign', '--verify', '--strict', path)


def build_signer_ios18(output: Path, sdk: str) -> dict:
    cache = WORKSPACE / '.cache/appsync-signer-22G100'
    cache.mkdir(parents=True, exist_ok=True)
    compiler = run('xcrun', 'clang', '--version', capture=True).stdout
    identity = dict(
        sources=SOURCES,
        wrapper=sha(APPSYNC_SRC / 'ldid-library.cpp'),
        ldid_patch=sha(APPSYNC_SRC / 'ldid-adhoc.patch'),
        sdk=sdk,
        target=TARGET,
        compiler=compiler,
    )
    key = hashlib.sha256(json.dumps(identity, sort_keys=True).encode()).hexdigest()[:16]
    dest = cache / key
    lib_cached, rep_cached = dest / SIGNER_LIB, dest / 'build.json'
    if rep_cached.is_file() and lib_cached.is_file():
        rep = json.loads(rep_cached.read_text())
        if rep.get('sha256') == sha(lib_cached):
            output.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(lib_cached, output)
            output.chmod(0o755)
            return rep

    archives = cache / 'sources'
    archives.mkdir(exist_ok=True)

    def fetch(item):
        name, rec = item
        arch = archives / (rec['directory'] + '.tar.gz')
        if not arch.is_file():
            print(f'Fetching {name} ({rec["commit"][:8]})...', flush=True)
            with urllib.request.urlopen(rec['url'], timeout=120) as resp:
                data = resp.read()
            if hashlib.sha256(data).hexdigest() != rec['sha256']:
                raise ValueError('digest mismatch: ' + name)
            arch.write_bytes(data)
        if sha(arch) != rec['sha256']:
            raise ValueError('digest mismatch: ' + name)
        return name, arch

    with concurrent.futures.ThreadPoolExecutor(max_workers=3) as pool:
        fetched = dict(pool.map(fetch, SOURCES.items()))

    dest.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='build-', dir=dest) as tmp:
        work = Path(tmp)
        srcs = {}
        for name, arch in fetched.items():
            with tarfile.open(arch) as tf:
                tf.extractall(work, filter='data')
            srcs[name] = work / SOURCES[name]['directory']
        flags = ['-target', TARGET, '-isysroot', sdk, '-O2']
        crypto = cache / ('crypto-' + key)
        if not ((crypto / 'sha256').is_file() and (crypto / 'libcrypto.a').is_file()
                and (crypto / 'sha256').read_text() == sha(crypto / 'libcrypto.a')):
            bdir = work / 'crypto'
            bdir.mkdir()
            cfg = bdir / 'unixnu-ios.conf'
            cfg.write_text(OPENSSL_CONFIG)
            env = dict(os.environ, CC='xcrun clang', CFLAGS=' '.join(flags),
                       AR='xcrun ar', RANLIB='xcrun ranlib')
            print('Building static OpenSSL libcrypto for arm64e-apple-ios18.6...', flush=True)
            run('perl', srcs['openssl'] / 'Configure', '--config=' + str(cfg), 'unixnu-ios',
                'no-shared', 'no-tests', 'no-apps', 'no-asm', 'no-module', 'no-engine',
                '--prefix=' + str(bdir / 'install'), cwd=bdir, env=env)
            run('make', '-j' + str(min(os.cpu_count() or 4, 8)), 'build_libs', cwd=bdir, env=env)
            crypto.mkdir(exist_ok=True)
            shutil.copytree(srcs['openssl'] / 'include', crypto / 'include', dirs_exist_ok=True)
            shutil.copytree(bdir / 'include', crypto / 'include', dirs_exist_ok=True)
            shutil.copyfile(bdir / 'libcrypto.a', crypto / 'libcrypto.a')
            (crypto / 'sha256').write_text(sha(crypto / 'libcrypto.a'))

        plist = srcs['libplist']
        (work / 'config.h').write_text('\n'.join('#define ' + n + ' 1' for n in (
            'HAVE_STRDUP', 'HAVE_STRNDUP', 'HAVE_STRERROR', 'HAVE_GMTIME_R', 'HAVE_LOCALTIME_R',
            'HAVE_TIMEGM', 'HAVE_STRPTIME', 'HAVE_MEMMEM', 'HAVE_TM_TM_GMTOFF', 'HAVE_TM_TM_ZONE',
            '__LITTLE_ENDIAN__')) + '\n#define PACKAGE_VERSION "2.7.0"\n')
        objs = []
        for c in sorted((plist / 'src').glob('*.c')) + sorted((plist / 'libcnary').glob('*.c')):
            o = work / (c.stem + '.o')
            run('xcrun', 'clang', *flags, '-DHAVE_CONFIG_H', '-DLIBPLIST_STATIC', '-I', work,
                '-I', plist / 'include', '-I', plist / 'src', '-I', plist / 'libcnary/include',
                '-c', c, '-o', o)
            objs.append(o)
        run('xcrun', 'ar', 'rcs', work / 'libplist.a', *objs)

        ldid = srcs['ldid']
        run('patch', '-p1', '-i', APPSYNC_SRC / 'ldid-adhoc.patch', cwd=ldid)
        run('xcrun', 'clang++', *flags, '-std=c++11', '-fvisibility=hidden', '-DLDID_VERSION="UniXNU-af86971"',
            '-I', ldid, '-I', crypto / 'include', '-I', plist / 'include',
            '-c', APPSYNC_SRC / 'ldid-library.cpp', '-o', work / 'ldid-library.o')
        run('xcrun', 'clang++', *flags, '-dynamiclib', work / 'ldid-library.o',
            crypto / 'libcrypto.a', work / 'libplist.a',
            '-install_name', SIGNER_INSTALL_NAME, '-Wl,-exported_symbol,' + SIGNER_EXPORT,
            '-Wl,-dead_strip', '-o', work / SIGNER_LIB)
        exported = run('xcrun', 'nm', '-gU', '-j', work / SIGNER_LIB, capture=True).stdout.split()
        if exported != [SIGNER_EXPORT]:
            raise ValueError('unexpected exports: ' + ' '.join(exported))
        shutil.copyfile(work / SIGNER_LIB, lib_cached)
        lib_cached.chmod(0o755)
        licenses = dest / 'licenses'
        licenses.mkdir(exist_ok=True)
        for name, cands in {'ldid': ['COPYING', 'LICENSE'], 'openssl': ['LICENSE.txt'],
                            'libplist': ['COPYING.LESSER', 'COPYING']}.items():
            for fn in cands:
                if (srcs[name] / fn).is_file():
                    shutil.copyfile(srcs[name] / fn, licenses / (name + '-' + fn))
        rep = dict(identity, sha256=sha(lib_cached), library=SIGNER_INSTALL_NAME,
                   export=SIGNER_EXPORT, cache=str(dest))
        rep_cached.write_text(json.dumps(rep, indent=2) + '\n')

    output.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(lib_cached, output)
    output.chmod(0o755)
    return rep


def build_from_root(os_root: Path, output: Path) -> dict:
    sdk = run('xcrun', '--sdk', 'iphoneos', '--show-sdk-path', capture=True).stdout.strip()
    cache_key = hashlib.sha256(json.dumps({
        'pins': PINS_22G100,
        'AppSync.m': sha(APPSYNC_SRC / 'AppSync.m'),
        'Signing.h': sha(APPSYNC_SRC / 'Signing.h'),
        'Signing.m': sha(APPSYNC_SRC / 'Signing.m'),
        'ldid-library.cpp': sha(APPSYNC_SRC / 'ldid-library.cpp'),
        'ldid-adhoc.patch': sha(APPSYNC_SRC / 'ldid-adhoc.patch'),
        'appinst.m': sha(APPSYNC_SRC / 'appinst.m'),
        'macho.py': sha(APPSYNC_SRC / 'macho.py'),
        'sdk': sdk,
        'target': TARGET,
    }, sort_keys=True).encode()).hexdigest()[:16]

    rep_path = output / 'report.json'
    if rep_path.is_file():
        rep = json.loads(rep_path.read_text())
        if rep.get('cache_key') == cache_key and all((output / rel).is_file() for rel in rep['files']):
            print(f'Reusing cached 22G100 AppSync adapter ({cache_key}): {output}', flush=True)
            return rep

    output.mkdir(parents=True, exist_ok=True)
    patched = {dest: add_dylib((os_root / source).read_bytes(), DYLIB, pin)
               for source, (dest, pin) in PINS_22G100.items()}

    with tempfile.TemporaryDirectory(prefix='build-', dir=output) as tmp:
        work = Path(tmp)
        for d in ('lib', 'libexec', 'helper', SPRINGBOARD_COPY):
            (work / d).mkdir(parents=True)
        flags = ['-target', TARGET, '-isysroot', sdk, '-fobjc-arc', '-O2',
                 '-Wall', '-Wextra', '-Werror', '-framework', 'Foundation']
        run('xcrun', 'clang', *flags, '-dynamiclib',
            APPSYNC_SRC / 'AppSync.m', APPSYNC_SRC / 'Signing.m',
            '-install_name', DYLIB, '-Wl,-reexport_framework,Foundation',
            '-Wl,-compatibility_version,3000', '-Wl,-current_version,5027.0.69',
            '-o', work / 'lib/UniXNUAppSync.dylib')
        sign(work / 'lib/UniXNUAppSync.dylib', 'org.unixnu.appsync')

        signing = build_signer_ios18(work / 'lib' / SIGNER_LIB, sdk)
        sign(work / 'lib' / SIGNER_LIB, 'org.unixnu.ldid')
        shutil.copytree(Path(signing['cache']) / 'licenses', work / 'libexec/appsync-licenses')

        run('xcrun', 'clang', *flags, APPSYNC_SRC / 'appinst.m', '-o', work / 'libexec/unixnu-appinst')
        ent_file = work / 'appinst-entitlements.plist'
        ent_file.write_bytes(plistlib.dumps({
            'application-identifier': 'org.unixnu.appinst',
            'platform-application': True,
            'com.apple.private.mobileinstall.allowedSPI': ['Install', 'InstallForLaunchServices'],
            'com.apple.security.exception.mach-lookup.global-name': ['com.apple.mobile.installd'],
        }))
        sign(work / 'libexec/unixnu-appinst', 'org.unixnu.appinst', ent_file)

        for source, dest in ((HELPER, 'helper'), (SPRINGBOARD, SPRINGBOARD_COPY)):
            shutil.copytree(os_root / source, work / dest, dirs_exist_ok=True)
            (work / dest / 'UniXNUAppSync.runtime').write_text('22G100\n')

        originals = {}
        for source, (dest, pin) in PINS_22G100.items():
            orig, target = os_root / source, work / dest
            before_ent = entitlements(orig)
            ident = details(orig)['identifier']
            target.write_bytes(patched[dest])
            target.chmod(0o755)
            sign(target)
            if entitlements(target) != before_ent or details(target)['identifier'] != ident:
                raise ValueError('OS entitlements or identifier changed: ' + source)
            originals[source] = dict(sha256=pin, entitlements_preserved=True)

        files = {}
        for rel in ['lib/UniXNUAppSync.dylib', 'lib/' + SIGNER_LIB, 'libexec/unixnu-appinst', *patched]:
            p = work / rel
            files[rel] = dict(details(p), sha256=sha(p))

        for d in ('lib', 'libexec', 'helper', 'coreservices'):
            prev = output / d
            if prev.exists():
                shutil.rmtree(prev)
            shutil.move(work / d, prev)

        rep = dict(
            target='ios18.6',
            build='22G100',
            cache_key=cache_key,
            originals=originals,
            files=files,
            cdhashes=[files[rel]['cdhash'] for rel in files],
            directories={f'appsync/{d}': d for d in ('lib', 'libexec', 'helper', 'coreservices')},
        )
        rep_path.write_text(json.dumps(rep, indent=2) + '\n')
    print(f'Built AppSync 22G100 adapter ({len(rep["cdhashes"])} signed binaries): {output}', flush=True)
    return rep


def build_from_dmg(dmg: Path, output: Path) -> dict:
    # Fast-path cache check before mounting the 8 GB rootfs DMG.
    sdk = run('xcrun', '--sdk', 'iphoneos', '--show-sdk-path', capture=True).stdout.strip()
    cache_key = hashlib.sha256(json.dumps({
        'pins': PINS_22G100,
        'AppSync.m': sha(APPSYNC_SRC / 'AppSync.m'),
        'Signing.h': sha(APPSYNC_SRC / 'Signing.h'),
        'Signing.m': sha(APPSYNC_SRC / 'Signing.m'),
        'ldid-library.cpp': sha(APPSYNC_SRC / 'ldid-library.cpp'),
        'ldid-adhoc.patch': sha(APPSYNC_SRC / 'ldid-adhoc.patch'),
        'appinst.m': sha(APPSYNC_SRC / 'appinst.m'),
        'macho.py': sha(APPSYNC_SRC / 'macho.py'),
        'sdk': sdk,
        'target': TARGET,
    }, sort_keys=True).encode()).hexdigest()[:16]
    rep_path = output / 'report.json'
    if rep_path.is_file():
        rep = json.loads(rep_path.read_text())
        if rep.get('cache_key') == cache_key and all((output / rel).is_file() for rel in rep['files']):
            print(f'Reusing cached 22G100 AppSync adapter ({cache_key}): {output}', flush=True)
            return rep

    mnt = Path(tempfile.mkdtemp(prefix='mnt-22g100-'))
    run('hdiutil', 'attach', '-readonly', '-nobrowse', '-mountpoint', mnt, dmg, capture=True)
    try:
        return build_from_root(mnt, output)
    finally:
        subprocess.run(['hdiutil', 'detach', str(mnt)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        shutil.rmtree(mnt, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--dmg', type=Path, default=WORKSPACE / 'build/ipsw/22G100/043-18695-102.dmg')
    ap.add_argument('--output', type=Path, default=WORKSPACE / 'build/appsync-22G100')
    args = ap.parse_args()
    build_from_dmg(args.dmg.resolve(), args.output.resolve())


if __name__ == '__main__':
    main()
