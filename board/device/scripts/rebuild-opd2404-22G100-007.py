#!/usr/bin/env python3
"""Rebuild OPD2404 22G100 / 007 through 041 from the local 005 build tree.

Host only. Creates a fresh build directory, never boots or flashes. The RTC
reference is specific to the current tablet. Do not reuse on another board.
"""
import argparse
import tempfile
import time
from pathlib import Path
import hashlib, os, subprocess as sp, sys, shlex, json, shutil, tomllib, importlib.util

if not __debug__:
    raise SystemExit("Assertions required")
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--build", choices=("007","008","009","010","011","012","013","014","015","016","017","017a","018","019","020","021","022","023","024","025","026","027","028","029","030","031","032","033","034","035","036","037","038","039","040","041"), default="007",
                    help="008 orders Iris, 009 adds J720 services, 010 keeps OPD display identity, 011 adjusts composition and audio, 012 restores app registration, 013 binds video callbacks and changes heap colors, 014 adds input source, posture, UI and backdrop changes, 015 adds microphone reads, Iris page ownership, motion diagnostics and rotation fixes, 016 corrects Iris ABI, buttons, GPU demand and pacing, 017 updates poster scheduling, display and tile encoding, 017a fixes CPU set publication, 018 adds compositor and display scheduling, 019 updates compositing, motion and brightness ramps, 020 updates rotated sampling, presentation, wallpaper and clock, 021 adds 22G100 AppSync, fixes idle power/heat pinning and exposes charging power telemetry, 022 supplies J522 product-id for CoreMotion rotation/location, Chamois/Medusa multitasking and instant AssistiveTouch startup, 023 adds flat-boot AssistiveTouch orientation bridge, all-process/IOSurface first-use GMEM clear for black bars, non-fb CA display portrait blur sampling, and lock/wake transition boost, 024 adds universal wallpaper cache compaction (landscape/dark/ax/descriptors/all providers), SBRendererService shared shader cache, and padded-plane rotation matching, 025 fixes 22G100 AppSync (FBSLegacySignatureValidationService/Facade + signer preload + missing application-identifier synthesis), unlocks Stage Manager/Chamois multitasking (removing SpringBoard/Preferences from vmm-hide), replaces stepped backlight fade with 250Hz KTZ8866 smoothstep, and applies SM8650 idle/thermal/widget CPU governor fixes to the live PadCpuFreq.cpp, 026 fixes installd Seatbelt flock(EPERM) denial in Signing.m and non-root chown(EPERM) in ldid Commit() so unsigned and ad-hoc IPAs install and launch cleanly end-to-end, 027 updates Metal sampling, gallery, power and window diagnostics, 028 reviews attachment storage, backdrop orientation, gallery bounds and low-load scheduling, 029 addresses shadow sampling, poster demand and presentation, 030 checks pool reuse and honors board scanout capabilities, 031 uses renderer-scoped MSL caches, 032 filters isolated low duty-cycle spikes and traces gallery draws, 033 fixes QcomIris kernel UAF panics (VtParavirt clientClose + VtHost workerMain), wallpaper extension Jetsam crash (1 compiler worker), remaining UBWC4/Stencil8 GMEM black bars, portrait blur routing, residual 770MHz idle GPU spikes + 93.9C CPU/L3/DDR thermal caps + wake/rotation pre-boost, AirDrop/AWDL 5-bug suite (CATSPolicy, same-ch RXDMA, scan coex, HWDP coex, -78dBm sync), PosterBoard shader cache + PluginKitPlugin/.surface compaction + ipt_* stitching, and macOS SDKROOT host-test SIGKILL, 034–036 add AWDL, compositor, power and HEIF changes, 037 uses local poster metadata and refines panel damage and DDR votes, 038 isolates per-command damage and replays first flat wake, 039 traces per-core stalls and corrects lock preview sampling, 040 handles either preview order, 041 updates startup and rendering")
parser.add_argument("--rtc-anchor", help="010 through 041, measured counter,UTC pair for this board")
parser.add_argument("--baseline-dir", type=Path, default=None, help="Baseline release dir (default: build/release-22G100)")
parser.add_argument("--skip-baseline-boot-hash", action="store_true", help="Allow custom clean-bootstrapped baseline boot.img")
args = parser.parse_args()
# 017a keeps all 017 features and changes only CPU set publication.
display_041 = args.build == '041'
display_040 = args.build == '040' or display_041
display_039 = args.build == '039' or display_040
display_038 = args.build == '038' or display_039
display_037 = args.build == '037' or display_038
display_036 = args.build == '036' or display_037
display_035 = args.build == '035' or display_036
display_034 = args.build == '034' or display_035
display_033 = args.build == '033' or display_034
display_032 = args.build == '032' or display_033
display_031 = args.build == '031' or display_032
display_030 = args.build == '030' or display_031
display_029 = args.build == '029' or display_030
display_028 = args.build == '028' or display_029
display_027 = args.build == '027' or display_028
display_026 = args.build == '026' or display_027
display_025 = args.build == '025' or display_026
display_024 = args.build == '024' or display_025
display_023 = args.build == '023' or display_024
display_022 = args.build == '022' or display_023
display_021 = args.build == '021' or display_022
display_020 = args.build == '020' or display_021
display_019 = args.build == '019' or display_020
display_018 = args.build == '018' or display_019
pset_fix = args.build == '017a' or display_018
revision = '017' if pset_fix else args.build
poster = revision in ('012','013','014','015','016','017')
composite = revision == '011' or poster
recovery = revision == '010' or composite
services = revision == '009' or recovery
# Historical builds only. Presence of bundle strings in a store did not
# establish that LaunchServices had registered the union's system apps.
retain_ls = revision in ('009', '010', '011')
floor = int(time.time())
if recovery:
    try:
        counter, utc = map(int, (args.rtc_anchor or '').split(','))
        if not (0 < counter < utc and 1672531200 <= utc <= floor):
            raise ValueError
    except ValueError:
        parser.error(f'{revision} requires --rtc-anchor COUNTER,UTC from this tablet after its last RTC reset')
    if display_020 and (counter, utc) == (1545, 1798383803):
        parser.error("019 recorded a stale clock offset. Supply the current clock sample, not the 018 reference.")
    anchor = f'{counter},{utc}'
elif args.rtc_anchor is not None:
    parser.error('--rtc-anchor is only supported for 010 through 041')
else:
    anchor = '56550794,1798344745'
os.umask(0o077)
root = Path(__file__).resolve().parents[3]
out = Path(tempfile.mkdtemp(prefix=f'rebuild-{args.build}-', dir=root / 'build'))
work = out / 'work'
work.mkdir()
print(f"Isolated output {out}", flush=True)
old = (args.baseline_dir.resolve() if args.baseline_dir else root / 'build/release-22G100')
skip_base_hash = args.skip_baseline_boot_hash or os.environ.get('OPD_SKIP_BASELINE_BOOT_HASH') == '1'
disp_work = work
p = 'ipados-18.6.2-22G100'
t = root / 'build/unixnu-out/caihong' / p / 'opd2404_ipados18/tree'
b = root / 'board/device'
obj = t / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837'
storage = t / 'build/sheng-source-storage'

os.environ.update(
    OPD_MEDIA_22G100='1',
    OPD_IRIS_ORDERED_INIT='1' if revision != '007' else '0',
    OPD_SERVICES_009='1' if services else '0',
    OPD_RECOVERY_010='1' if recovery else '0',
    OPD_COMPOSITE_011='1' if composite else '0',
    OPD_POSTER_012='1' if poster else '0',
    OPD_IRIS_ROOT_012='1' if poster else '0',
    OPD_IRIS_CALLBACKS_013='1' if revision in ('013','014','015','016','017') else '0',
    OPD_HEAP_013='1' if revision in ('013','014','015','016','017') else '0',
    OPD_INPUT_SOURCE_014='1' if revision in ('014','015','016','017') else '0',
    OPD_RUNTIME_014='1' if revision in ('014','015','016','017') else '0',
    OPD_MIC_015='1' if revision in ('015','016','017') else '0',
    OPD_IRIS_015='1' if revision in ('015','016','017') else '0',
    OPD_RUNTIME_015='1' if revision in ('015','016','017') else '0',
    OPD_IRIS_016='1' if revision in ('016','017') else '0',
    OPD_RUNTIME_016='1' if revision in ('016','017') else '0',
    OPD_IRIS_017='1' if revision == '017' else '0',
    OPD_RUNTIME_017='1' if revision == '017' else '0',
    OPD_RUNTIME_041='1' if display_041 else '0',
    OPD_RUNTIME_040='1' if display_040 else '0',
    OPD_RUNTIME_039='1' if display_039 else '0',
    OPD_RUNTIME_038='1' if display_038 else '0',
    OPD_RUNTIME_037='1' if display_037 else '0',
    OPD_RUNTIME_036='1' if display_036 else '0',
    OPD_RUNTIME_035='1' if display_035 else '0',
    OPD_RUNTIME_034='1' if display_034 else '0',
    OPD_RUNTIME_033='1' if display_033 else '0',
    OPD_RUNTIME_032='1' if display_032 else '0',
    OPD_RUNTIME_031='1' if display_031 else '0',
    OPD_RUNTIME_030='1' if display_030 else '0',
    OPD_RUNTIME_029='1' if display_029 else '0',
    OPD_RUNTIME_028='1' if display_028 else '0',
    OPD_RUNTIME_027='1' if display_027 else '0',
    OPD_RUNTIME_025='1' if display_025 else '0',
    OPD_RUNTIME_024='1' if display_024 else '0',
    OPD_RUNTIME_023='1' if display_023 else '0',
    OPD_RUNTIME_020='1' if display_020 else '0',
    OPD_RUNTIME_019='1' if display_019 else '0',
    OPD_RUNTIME_018='1' if display_018 else '0',
    OPD_RTC_FLOOR=str(floor),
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

def build_processor_set():
    # Stage the same patch used by clean builds without changing the shared XNU tree.
    rec = load(obj / 'osfmk/DEVELOPMENT/processor.o.json')
    rel = Path('osfmk/kern/processor.c')
    src = Path(rec['file'])
    assert src.resolve() == (t / '.cache/xnu-work' / rel).resolve()
    dest = work / rel
    dest.parent.mkdir(parents=True)
    shutil.copyfile(src, dest)
    patch = b / 'patches/xnu-11417/opd2404-pset-publication.patch'
    if 'EDGE readers may follow pset->node' not in dest.read_text():
        run('git', 'apply', '--no-index', '-p1', patch, cwd=work)
    body = dest.read_text().split('\npset_init(\n', 1)[1].split('\n}', 1)[0]
    order = ['lck_spin_lock(&pset_node_lock)', 'pset->node = node;',
             'os_atomic_store(&pset_array[pset->pset_id], pset, release);',
             'bit_set(node->pset_map, pset->pset_id);', 'lck_spin_unlock(&pset_node_lock)']
    assert all(body.count(step) == 1 for step in order)
    assert sorted(order, key=body.index) == order
    flags = rec['arguments'].copy()
    flags[flags.index(str(src))] = str(dest)
    compile_source(flags + ['-iquote', str(src.parent)], rec['directory'], work / 'processor.o')

def build_poster_lookup019():
    from opd2404_poster019 import stage_lookup019
    rec = load(obj / 'bsd/DEVELOPMENT/vfs_lookup.o.json')
    src = Path(rec['file'])
    assert src.resolve() == (t / '.cache/xnu-work/bsd/vfs/vfs_lookup.c').resolve()
    staged = work / 'vfs_lookup.c'
    stage_lookup019(src, staged, runtime028=display_028, runtime029=display_029)
    args = rec['arguments'].copy()
    args[args.index(str(src))] = str(staged)
    compile_source(args + ['-iquote', str(src.parent)], rec['directory'], work/'vfs_lookup.o')

def link():
    trace()
    args = load(storage / 'BootLog.command.json')
    compile_source(args + ['-Wno-error','-DOPD_USES_PADWIFI_RUNTIME=1'], obj / 'osfmk/DEVELOPMENT', work / 'BootLog.o')
    # This target uses PadWifiRuntime, not the unlinked WifiProbe logger.
    # Its weak dummy rings have no writer. Omit both them and their reader.
    original = storage / 'BootLogDefaults.c'
    source = work / original.name
    fields = (' native_wifi_note[', ' native_wifi_text[')
    rows = original.read_text().splitlines(keepends=True)
    keep = [x for x in rows if not any(token in x for token in fields)]
    assert len(rows) - len(keep)==2
    source.write_text(''.join(keep))
    args = load(storage / 'BootLogDefaults.command.json')
    args[args.index(str(original))]=str(source)
    compile_source(args, obj/'osfmk/DEVELOPMENT', work/'BootLogDefaults.o')
    iokit = load(obj / 'iokit/DEVELOPMENT/IOPlatformExpert.cpo.json')
    compile_source(load(storage / 'SourceStorage.command.json'), iokit['directory'], work / 'SourceStorage.o')
    compile_source(load(storage / 'NativeUfs.command.json'), iokit['directory'], work / 'NativeUfs.o')
    llvm_bin = Path(sp.check_output(['brew', '--prefix', 'llvm'], text=True).strip()) / 'bin'
    run(llvm_bin / 'llvm-objcopy', '--remove-section=__DATA,__mod_init_func',
        '--globalize-symbol=__GLOBAL__sub_I_NativeUfs.cpp', work / 'NativeUfs.o', work / 'NativeUfs.late.o', cwd=work)
    lib = 'libShengSourceStorage.a'
    shutil.copyfile(storage / lib, work / lib)
    compile_source(load(storage / 'BootWatchdogPolicy.command.json'), obj / 'bsd/DEVELOPMENT', work / 'BootWatchdogPolicy.o')
    run('xcrun', 'ar', 'rcs', work / lib, work / 'BootLogDefaults.o', work / 'BootLog.o', work / 'SourceStorage.o', work / 'NativeUfs.late.o', work / 'BootWatchdogPolicy.o', cwd=work)
    rec = load(obj / 'bsd/DEVELOPMENT/kern_exec.o.json')
    if retain_ls or display_021:
        original_exec = Path(rec['file'])
        source = original_exec.read_text()
        if retain_ls:
            decl = 'static void\nnative_ls_store_drop('
            check = '\t\t\tlooked++;\n\t\t\tfor (unsigned j = 0; j < n; ++j) {'
            assert source.count(decl) == source.count(check) == 1
            source = source.replace(decl, '#include "OpdLaunchServices.h"\n' + decl)
            source = source.replace(check, '''\t\t\tlooked++;
            if (k == 0 && n == 1 && opd_ls_complete(path, parents[k], containers[i], files[0], ctx)) {
                printf("cai-ls: clean 22G100 cache retained\\n");
                continue;
            }
            for (unsigned j = 0; j < n; ++j) {''')
            shutil.copyfile(b/'package/OpdLaunchServices.h',work/'OpdLaunchServices.h')
        if display_021:
            from opd2404_appsync021 import patch_kern_exec_text021
            source = patch_kern_exec_text021(source)
        staged = work / 'kern_exec.c'
        staged.write_text(source)
        args = rec['arguments']
        args[args.index(str(original_exec))] = str(staged)
        args.extend(['-iquote', str(original_exec.parent)])
    compile_source(rec['arguments'], rec['directory'], work / 'kern_exec.o')
    if display_021:
        from opd2404_appsync021 import stage_trustcache021, stage_ubc_subr021
        tc_rec = load(obj / 'bsd/DEVELOPMENT/kern_trustcache.o.json')
        tc_src = Path(tc_rec['file'])
        tc_staged = work / 'kern_trustcache.c'
        stage_trustcache021(tc_src, tc_staged, root / 'drivers/opd2404-src/appsync_trust.inc')
        tc_args = tc_rec['arguments'].copy()
        tc_args[tc_args.index(str(tc_src))] = str(tc_staged)
        compile_source(tc_args + ['-iquote', str(tc_src.parent), '-iquote', str(work)], tc_rec['directory'], work / 'kern_trustcache.o')
        ubc_rec = load(obj / 'bsd/DEVELOPMENT/ubc_subr.o.json')
        ubc_src = Path(ubc_rec['file'])
        ubc_staged = work / 'ubc_subr.c'
        stage_ubc_subr021(ubc_src, ubc_staged)
        ubc_args = ubc_rec['arguments'].copy()
        ubc_args[ubc_args.index(str(ubc_src))] = str(ubc_staged)
        compile_source(ubc_args + ['-iquote', str(ubc_src.parent)], ubc_rec['directory'], work / 'ubc_subr.o')
    rec_vfs = load(obj / 'bsd/DEVELOPMENT/kpi_vfs.o.json')
    compile_source(rec_vfs['arguments'], rec_vfs['directory'], work / 'kpi_vfs.o')
    rec_uc = load(obj / 'iokit/DEVELOPMENT/IOUserClient.cpo.json')
    compile_source(rec_uc['arguments'], rec_uc['directory'], work / 'IOUserClient.cpo')
    # OPD2404 uses a 2x boot framebuffer. Use XNU's native build option
    # for 1x/2x progress art so the media drivers fit without moving kexts.
    pe = obj / 'pexpert/DEVELOPMENT/pe_init.o'
    pe_rec = load(pe.with_suffix('.o.json'))
    compile_source(pe_rec['arguments'] + ['-DPEXPERT_NO_3X_IMAGES=1'], pe_rec['directory'], work / 'pe_init.o')
    entries = (obj / 'link.filelist').read_text().splitlines()
    if display_019:
        build_poster_lookup019()
        entries[entries.index(str(obj/'bsd/DEVELOPMENT/vfs_lookup.o'))] = str(work/'vfs_lookup.o')
    if pset_fix:
        build_processor_set()
        entries[entries.index(str(obj / 'osfmk/DEVELOPMENT/processor.o'))] = str(work / 'processor.o')
    entries[entries.index(str(pe))] = str(work / 'pe_init.o')
    entries[entries.index(str(obj / 'bsd/DEVELOPMENT/kdebug.o'))] = str(work / 'kdebug.o')
    entries[entries.index(str(obj / 'bsd/DEVELOPMENT/kern_exec.o'))] = str(work / 'kern_exec.o')
    if display_021:
        entries[entries.index(str(obj / 'bsd/DEVELOPMENT/kern_trustcache.o'))] = str(work / 'kern_trustcache.o')
        entries[entries.index(str(obj / 'bsd/DEVELOPMENT/ubc_subr.o'))] = str(work / 'ubc_subr.o')
    entries[entries.index(str(obj / 'bsd/DEVELOPMENT/kpi_vfs.o'))] = str(work / 'kpi_vfs.o')
    entries[entries.index(str(obj / 'iokit/DEVELOPMENT/IOUserClient.cpo'))] = str(work / 'IOUserClient.cpo')
    (work / 'link.filelist').write_text('\n'.join(entries) + '\n')
    ld = shlex.split((obj / '.LDFLAGS').read_text().replace('\x00', ''))
    assert ld[-1] == '-lcc_kext'
    archives = next(obj.glob('mach*.link/*.linkarchives')).read_text()
    original = t / 'build/native-legacy-display/libNativeLegacyDisplay.late.a'
    updated = disp_work / 'tree/build/native-legacy-display/libNativeLegacyDisplay.late.a'
    awdl_orig = t / 'build/native-legacy-display/nw_mainline_awdl.a'
    awdl_upd = disp_work / 'tree/build/native-legacy-display/nw_mainline_awdl.a'
    assert str(original) in archives and str(storage / lib) in archives and updated.exists()
    assert str(awdl_orig) in archives and awdl_upd.exists()
    archives = (archives
        .replace(str(storage / lib), str(work / lib))
        .replace(str(original), str(updated))
        .replace(str(awdl_orig), str(awdl_upd)))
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

def metal_build():
    build = work / 'metal'
    dest = build / 'out'
    dest.mkdir(parents=True)
    # The portable builder validates this cache against its own source key.
    cache = root / 'build/metal-arm64e-ios18.6/out'
    for name in ('rust-meta.json', 'rust-auth.a'):
        if (cache / name).is_file():
            shutil.copyfile(cache / name, dest / name)
    run(sys.executable, '-B', root / 'metal/build_metal_portable.py', '--arch', 'arm64e',
        '--ios-version', '18.6', '--build-dir', build, cwd=root)


def module_hash(bundle):
    run('codesign', '--verify', '--strict', bundle)
    info = sp.check_output(['codesign', '-dvvv', bundle], stderr=sp.STDOUT, text=True)
    cdhash, = (line[7:] for line in info.splitlines() if line.startswith('CDHash='))
    assert len(bytes.fromhex(cdhash)) == 20
    return cdhash


def pack():
    assert out != old and (skip_base_hash or digest(old/'boot.img') == '0921175cc31723be67fd08b19552ac16fdb582483996fdbc42163a57f21aa26f')
    hal = out/'hal'
    run(sys.executable,'-B',b/'scripts/build-sheng-audio-hal.py',hal,'--opd2404-22G100')
    audio = hal / 'ShengAudio.driver'
    metal = work / 'metal/out/NativeAdrenoMetal.bundle'
    ah, mh = module_hash(audio), module_hash(metal)
    assert ah == load(hal/'trust.json')['cdhash']
    addon_args = ['board-audio/ShengAudio.driver', audio, 'addons/NativeAdrenoMetal.bundle', metal]
    trust_hashes = [ah, mh]
    if display_021:
        appsync_dir = root / 'build/appsync-22G100'
        run(sys.executable, '-B', b / 'scripts/build-opd2404-appsync-22G100.py', '--output', appsync_dir, cwd=root)
        as_rep = load(appsync_dir / 'report.json')
        for prefix, subdir in as_rep['directories'].items():
            addon_args.extend([prefix, appsync_dir / subdir])
        trust_hashes.extend(as_rep['cdhashes'])
    run(sys.executable, '-B', 'scripts/addon-add-dir.py', old/'gpuaddon.bin', out/'gpuaddon.bin', *addon_args)
    # Use the standard board packaging path for the locally built drivers (and AppSync on 021+).
    run(sys.executable, '-B', 'scripts/trust-append-module.py', old/'trustcache.bundle',
        out/'trustcache.bundle', *trust_hashes)
    for name in ('data-22G100.dbr', 'root.header', 'system-22G100.json'):
        shutil.copyfile(old / name, out / name)
    spec = importlib.util.spec_from_file_location('pack', b / 'scripts/pack-opd2404-22G100.py')
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    mod.OUT = out
    mod.DATA_SEED = out / 'data-22G100.dbr'
    sys.argv = ['pack', '--skip-simg-hash', '--data-first', '--rtc-anchor', anchor]
    if services:
        sys.argv.append('--j720-services')
    if recovery:
        sys.argv.append('--opd-board-identity')
        if display_022:
            sys.argv.append('--j522-product-id')
        if display_029:
            sys.argv.append('--j720-platform-name')
        (out/'clock.json').write_text(json.dumps({'counter':counter, 'utc':utc, 'floor':floor})+'\n')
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


assert skip_base_hash or digest(old/'boot.img') == '0921175cc31723be67fd08b19552ac16fdb582483996fdbc42163a57f21aa26f'
def kernel_build():
    board_build()
    link()
    prelink()
    check()

if revision == '017':
    # Separate output trees. Finish and validate both payloads before packaging.
    from concurrent.futures import ThreadPoolExecutor
    with ThreadPoolExecutor(max_workers=1) as executor:
        metal_job = executor.submit(metal_build)
        kernel_build()
        metal_job.result()
else:
    kernel_build()
    metal_build()
pack()
profile = (['--opd-board-identity'] if recovery else []) + (['--j522-product-id'] if display_022 else [])
run(sys.executable, '-B', b / 'scripts/check-opd2404-22G100-007.py', out,
    *(['--j720-services'] if services else []), *profile, *(['--appsync-021'] if display_021 else []),
    *(['--j720-platform-name'] if display_029 else []), cwd=root)
if revision != '007':
    run(sys.executable, '-B', b / 'scripts/check-opd2404-22G100-008.py', out, cwd=root)
if services:
    ls_check = [] if retain_ls else ['--rebuild-registration']
    if revision in ('014','015','016','017'): ls_check.append('--mic-control')
    if revision in ('015','016','017'): ls_check.append('--mic-015')
    run(sys.executable, '-B', b / 'scripts/check-opd2404-22G100-009.py', out, *profile, *ls_check, cwd=root)
if recovery:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-22G100-010.py', out, anchor, floor, *(['--j522-product-id'] if display_022 else []), cwd=root)
if composite:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-22G100-011.py', out, *(['--j522-product-id'] if display_022 else []), cwd=root)
if poster:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-22G100-012.py', out, cwd=root)
if revision in ('013','014','015','016','017'):
    run(sys.executable, '-B', b / 'scripts/check-opd2404-22G100-013.py', out, cwd=root)
if revision in ('014','015','016','017'):
    run(sys.executable, '-B', b / 'scripts/check-opd2404-22G100-014.py', out, cwd=root)
    run(sys.executable, '-B', b / 'scripts/check-opd2404-views-014.py', cwd=root)
if revision in ('015','016','017'):
    run(sys.executable, '-B', b / 'scripts/check-opd2404-iris-015.py', out, cwd=root)
    run(sys.executable, '-B', b / 'scripts/check-opd2404-pose-015.py', cwd=root)
    run(sys.executable, '-B', b / 'scripts/check-opd2404-22G100-015.py', out, cwd=root)
if revision in ('016','017'):
    run(sys.executable, '-B', b / 'scripts/opd2404-check-refresh.py', cwd=root)
    for check in ('keys', 'iris', 'cpu', 'dcvs', 'views', '22G100'):
        run(sys.executable, '-B', b / f'scripts/check-opd2404-{check}-016.py', out, cwd=root)
if revision == '017':
    for check in ('pacing', 'views', 'sleep', 'tiles'):
        run(sys.executable, '-B', b / f'scripts/check-opd2404-{check}-017.py', out, cwd=root)
if pset_fix:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-pset-017a.py', out, cwd=root)
if display_018:
    for check in ('schedule', 'portrait', 'artifacts', 'idle', 'stitch'):
        run(sys.executable, '-B', b / f'scripts/check-opd2404-{check}-018.py', out, cwd=root)
if display_019:
    for check in ('stitch','compose','fade','startup','motion','poster'):
        run(sys.executable, '-B', b / f'scripts/check-opd2404-{check}-019.py', out, cwd=root)
if display_020:
    for check in ('shadow','portrait','frame','editor','gpu','startup','stitch','clock'):
        run(sys.executable, '-B', b / f'scripts/check-opd2404-{check}-020.py', out, cwd=root)
if display_021:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-appsync-021.py', out, cwd=root)
if display_022:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-motion-022.py', out, cwd=root)
if display_023:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-023.py', out, cwd=root)
if display_024:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-024.py', out, cwd=root)
if display_025:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-025.py', out, cwd=root)
if display_026:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-026.py', out, cwd=root)
if display_027:
    for check in ('display', 'gallery', 'window', 'power', 'install'):
        run(sys.executable, '-B', b / f'scripts/check-opd2404-{check}-027.py', out, cwd=root)
if display_028:
    for check in ('display', 'gallery', 'poster', 'frame', 'power', 'stencil', 'iris', 'report'):
        run(sys.executable, '-B', b / f'scripts/check-opd2404-{check}-028.py', out, cwd=root)
if display_029:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-awdl-029.py', cwd=root)
    for check in ('poster', 'shadow', 'presentation'):
        run(sys.executable, '-B', b / f'scripts/check-opd2404-{check}-029.py', out, cwd=root)
if display_030:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-awdl-030.py', cwd=root)
    for check in ('pool', 'scanout', 'poster', 'gallerybind', 'msl'):
        run(sys.executable, '-B', b / f'scripts/check-opd2404-{check}-030.py', out, cwd=root)
if display_031:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-renderer-031.py', out, cwd=root)
if display_032:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-cadence-032.py', out, cwd=root)
    run(sys.executable, '-B', b / 'scripts/check-opd2404-gallery-draw-032.py', cwd=root)
if display_033:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-033.py', out, cwd=root)
if display_034:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-034.py', cwd=root)
if display_035:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-035.py', cwd=root)
if display_036:
    for area in ('system', 'render', 'poster', 'awdl'):
        run(sys.executable, '-B', b / f'scripts/check-opd2404-{area}-036.py', out, cwd=root)
if display_037:
    for area in ('poster', 'render', 'power'):
        run(sys.executable, '-B', b / f'scripts/check-opd2404-{area}-037.py', out, cwd=root)
    run(sys.executable, '-B', b / 'scripts/check-opd2404-report-037.py', cwd=root)
if display_038:
    for area in ('pose', 'render', 'poster', 'report'):
        run(sys.executable, '-B', b / f'scripts/check-opd2404-{area}-038.py', out, cwd=root)
if display_039:
    for area in ('stall', 'preview'):
        run(sys.executable, '-B', b / f'scripts/check-opd2404-{area}-039.py', out, cwd=root)
if display_040:
    run(sys.executable, '-B', b / 'scripts/check-opd2404-preview-040.py', out, cwd=root)
if display_041:
    for area in ('ax', 'photos', 'black', 'blur', 'poster'):
        run(sys.executable, '-B', b / f'scripts/check-opd2404-{area}-041.py', out, cwd=root)
print(f"Verified host candidate {out / 'boot.img'}")
