#!/usr/bin/env python3
"""Rebuild the OPD2404 22G100 / 006 candidate from the local 005 build tree.

Host only. Creates a fresh build directory, never boots or flashes. The RTC
reference is specific to the current tablet. Do not reuse on another board.
"""
import argparse
import tempfile
from pathlib import Path
import hashlib, os, subprocess as sp, sys, shlex, json, shutil, tomllib, importlib.util

if not __debug__:
    raise SystemExit("Assertions required")
argparse.ArgumentParser(description=__doc__).parse_args()
os.umask(0o077)
root = Path(__file__).resolve().parents[3]
out = Path(tempfile.mkdtemp(prefix='rebuild-006-', dir=root / 'build'))
work = out / 'work'
work.mkdir()
print(f"Isolated output {out}", flush=True)
old = root / 'build/release-22G100'
disp_work = work
p = 'ipados-18.6.2-22G100'
t = root / 'build/unixnu-out/caihong' / p / 'opd2404_ipados18/tree'
b = root / 'board/device'
obj = t / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837'
storage = t / 'build/sheng-source-storage'

os.environ.update(
    UNIXNU_XNU_ARCH='arm64e', UNIXNU_IOS_VERSION='18.6', UNIXNU_IPSW_BUILD='22G100',
    UNIXNU_DEVICE=str(b), UNIXNU_TREE=str(t), PYTHONDONTWRITEBYTECODE='1',
    SDKROOT=sp.check_output(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], text=True).strip()
)

def run(*args, cwd=t, **kw):
    sp.run([str(a) for a in args], check=True, cwd=cwd, **kw)

def digest(f):
    with f.open('rb') as fp:
        return hashlib.file_digest(fp, 'sha256').hexdigest()

def load(f):
    return json.loads(f.read_text().strip().rstrip(','))

def compile_source(args, directory, dest):
    args = list(args)
    args[args.index('-o') + 1] = str(dest)
    for opt, suffix in [('-MF', '.d'), ('-MJ', '.json')]:
        if opt in args:
            args[args.index(opt) + 1] = str(dest.with_suffix(suffix))
    with dest.with_suffix('.log').open('w') as fp:
        run(*args, cwd=directory, stderr=fp)
    print('compiled', dest.name)

def trace():
    rec = load(obj / 'bsd/DEVELOPMENT/kdebug.o.json')
    src = Path(rec['file'])
    assert src.name == 'kdebug.c' and src.resolve() == (t / '.cache/xnu-work/bsd/kern/kdebug.c').resolve()
    run(sys.executable, '-B', b / 'scripts/opd2404-sequence-source.py', src, work / 'kdebug.c')
    args = rec['arguments'].copy()
    args[args.index(str(src))] = str(work / 'kdebug.c')
    args.extend(['-iquote', str(src.parent)])
    compile_source(args, rec['directory'], work / 'kdebug.o')

def link():
    trace()
    args = load(storage / 'BootLog.command.json')
    compile_source(args + ['-Wno-error'], obj / 'osfmk/DEVELOPMENT', work / 'BootLog.o')
    iokit = load(obj / 'iokit/DEVELOPMENT/IOPlatformExpert.cpo.json')
    compile_source(load(storage / 'SourceStorage.command.json'), iokit['directory'], work / 'SourceStorage.o')
    compile_source(load(storage / 'NativeUfs.command.json'), iokit['directory'], work / 'NativeUfs.o')
    llvm_bin = Path(sp.check_output(['brew', '--prefix', 'llvm'], text=True).strip()) / 'bin'
    run(llvm_bin / 'llvm-objcopy', '--remove-section=__DATA,__mod_init_func',
        '--globalize-symbol=__GLOBAL__sub_I_NativeUfs.cpp', work / 'NativeUfs.o', work / 'NativeUfs.late.o', cwd=work)
    lib = 'libShengSourceStorage.a'
    shutil.copyfile(storage / lib, work / lib)
    compile_source(load(storage / 'BootWatchdogPolicy.command.json'), obj / 'bsd/DEVELOPMENT', work / 'BootWatchdogPolicy.o')
    run('xcrun', 'ar', 'rcs', work / lib, work / 'BootLog.o', work / 'SourceStorage.o', work / 'NativeUfs.late.o', work / 'BootWatchdogPolicy.o', cwd=work)
    rec = load(obj / 'bsd/DEVELOPMENT/kern_exec.o.json')
    compile_source(rec['arguments'], rec['directory'], work / 'kern_exec.o')
    rec_vfs = load(obj / 'bsd/DEVELOPMENT/kpi_vfs.o.json')
    compile_source(rec_vfs['arguments'], rec_vfs['directory'], work / 'kpi_vfs.o')
    rec_uc = load(obj / 'iokit/DEVELOPMENT/IOUserClient.cpo.json')
    compile_source(rec_uc['arguments'], rec_uc['directory'], work / 'IOUserClient.cpo')
    entries = (obj / 'link.filelist').read_text().splitlines()
    entries[entries.index(str(obj / 'bsd/DEVELOPMENT/kdebug.o'))] = str(work / 'kdebug.o')
    entries[entries.index(str(obj / 'bsd/DEVELOPMENT/kern_exec.o'))] = str(work / 'kern_exec.o')
    entries[entries.index(str(obj / 'bsd/DEVELOPMENT/kpi_vfs.o'))] = str(work / 'kpi_vfs.o')
    entries[entries.index(str(obj / 'iokit/DEVELOPMENT/IOUserClient.cpo'))] = str(work / 'IOUserClient.cpo')
    (work / 'link.filelist').write_text('\n'.join(entries) + '\n')
    ld = shlex.split((obj / '.LDFLAGS').read_text().replace('\x00', ''))
    assert ld[-1] == '-lcc_kext'
    archives = next(obj.glob('mach*.link/*.linkarchives')).read_text()
    original = t / 'build/native-legacy-display/libNativeLegacyDisplay.late.a'
    updated = disp_work / 'tree/build/native-legacy-display/libNativeLegacyDisplay.late.a'
    assert str(original) in archives and str(storage / lib) in archives and updated.exists()
    archives = archives.replace(str(storage / lib), str(work / lib)).replace(str(original), str(updated))
    run(*ld[:-1], '-filelist', work / 'link.filelist', 'lastkerneldataconst.o', 'lastkernelconstructor.o',
        'nonlto.o', 'version.o', '-o', native, ld[-1], *shlex.split(archives), cwd=obj)
    run(sys.executable, '-B', 'scripts/seal-source-crypto-kernel.py', native)
    print('linked', digest(native))

def prelink():
    prof = tomllib.loads((root / 'upstream/UniXNU/profiles/os' / p / 'profile.toml').read_text())['kernel']['prelink']
    conf = tomllib.loads((b / 'board.toml').read_text())['os_overrides'][p]['kernel']['prelink']
    roots = conf['roots'] + ['com.apple.driver.AppleHIDALSService', 'com.apple.driver.FairPlayIOKit']
    cache = root / 'build/ipsw/22G100/kernelcache.decompressed'
    assert digest(cache) == prof['kernelcache_sha256']
    run(sys.executable, '-B', prof['tool'], '--kernel', native, '--prelinked', cache, '--slide=' + prof['slide'],
        *(v for k in roots for v in ['--root', k]), '--early-security-init', conf['early_security_init'],
        *prof['extra_args'], '--output', out / 'kernel.macho')

def check():
    before, after = [load(d / 'kernel.json') for d in (old, out)]
    for k in ['closure', 'personalities_dropped', 'reference_sha256', 'missing', 'stubbed', 'early_security_init', 'matcher_signature']:
        if before[k] != after[k]:
            raise ValueError((k, before[k], after[k]))
    assert after['inputs']['native_sha256'] == digest(native)
    assert after['candidate_sha256'] == digest(out / 'kernel.macho')
    print('checked baseline', len(after['closure']), after['missing'], after['stubbed'])

def pack():
    assert out != old and digest(old/'boot.img') == '0921175cc31723be67fd08b19552ac16fdb582483996fdbc42163a57f21aa26f'
    hal = out/'hal'
    run(sys.executable,'-B',b/'scripts/build-sheng-audio-hal.py',hal,'--opd2404-22G100')
    run(sys.executable,'-B','scripts/addon-add-dir.py',old/'gpuaddon.bin',out/'gpuaddon.bin','board-audio/ShengAudio.driver',hal/'ShengAudio.driver')
    # Use the project's signing tool for this one rebuilt, owner-supplied HAL only.
    run('codesign','--verify','--strict',hal/'ShengAudio.driver')
    run(sys.executable,'-B','scripts/trust-append-module.py',old/'trustcache.bundle',out/'trustcache.bundle',load(hal/'trust.json')['cdhash'])
    for name in ('data-22G100.dbr', 'root.header', 'system-22G100.json'):
        shutil.copyfile(old / name, out / name)
    spec = importlib.util.spec_from_file_location('pack', b / 'scripts/pack-opd2404-22G100.py')
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    mod.OUT = out
    mod.DATA_SEED = out / 'data-22G100.dbr'
    sys.argv = ['pack', '--skip-simg-hash', '--data-first', '--rtc-anchor', '56550794,1798344745']
    mod.main()

native = work / 'mach.development.bcm2837.unstripped'

def board_build():
    tree = work / 'tree'
    (tree / 'build').mkdir(parents=True)
    (tree / 'scripts').mkdir()
    for item in ('.cache', 'components.toml', 'drivers', 'kits', 'build/xnu'):
        assert (t / item).exists(), item
        (tree / item).symlink_to(t / item)
    for item in ('build-arm-driver.py', 'kernel_target.py'):
        shutil.copyfile(t / 'scripts' / item, tree / 'scripts' / item)
    shutil.copytree(t / 'scripts/fbconsole', tree / 'scripts/fbconsole')
    run(sys.executable, '-B', b / 'scripts/build-opd2404-22G100-board.py',
        cwd=root, env=dict(os.environ, UNIXNU_TREE=str(tree)))


assert digest(old/'boot.img') == '0921175cc31723be67fd08b19552ac16fdb582483996fdbc42163a57f21aa26f'
board_build()
link()
prelink()
check()
pack()
run(sys.executable, '-B', b / 'scripts/check-opd2404-22G100-006.py', out, cwd=root)
print(f"Verified host candidate {out / 'boot.img'}")
