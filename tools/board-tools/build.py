"""Offline OPD2404 v520 build. Work only in a disposable, private tree."""
import os,sys,shutil,tempfile,subprocess as sp,json,hashlib,re
from pathlib import Path
R=Path(__file__).resolve().parents[1]
D='opd2404-ipados'
T=Path('UniXNU/out/caihong/ipados-27.0.1-24A446/opd2404_ipados/tree')
def call(*args,**kw):
    sp.run(args,check=True,**kw)
def prepare(w):
    print('Extracting pinned build inputs',flush=True)
    dev=R/'Development'
    if dev.exists():
        if not (dev/'.expanded').is_file(): raise SystemExit("Incomplete Development tree")
        shutil.copytree(dev,w,dirs_exist_ok=True,symlinks=True)
    else:
        extract(w)
    for repo in ('UniXNU/drivers/GopFramebuffer','ref/breezeczz-caihong-d573282f'):
        target=w/repo
        git=w/'Pin'/target.name
        call('git','clone','--quiet','--no-checkout',w/'Pin'/(target.name+'.bundle'),git)
        (git/'.git').rename(target/'.git')
    call('git','-C',w/'UniXNU/drivers/GopFramebuffer','cat-file','-e','87b464b9c7d480527559c2696ba14c06b1c123a3:NativeLegacyDisplay.cpp')
    
    d=w/D
    v=d/'v520'
    shutil.copytree(R/'Source',v)
    shutil.copytree(R/'Inputs/PadInfo',w/'PadInfo')
    (v/'work').mkdir()
    (v/'evidence').mkdir()
    o=w/T/'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837'
    old=(o/'link.filelist').read_text().split('/UniXNU/out/caihong/',1)[0]
    assert old.startswith('/') and len(old)>3
    (w/'original-prefix').write_text(old)
    developer=sp.check_output(['xcode-select','-p'],text=True).strip()
    for f in [*o.rglob('*.json'),*o.rglob('*.filelist'),*o.rglob('*.linkarchives'),o/'.LDFLAGS',
              w/T.parent/'kernel/kernel.json',*list((w/T/'build').glob('*/*.command.json'))]:
        if f.is_symlink():continue
        raw=f.read_bytes()
        new=raw.replace(old.encode(),os.fsencode(w)).replace(b'/Applications/Xcode.app/Contents/Developer',os.fsencode(developer))
        if new!=raw:f.write_bytes(new)
    return v
def run(w,names):
    os.chdir(w)
    v=w/D/'v520'
    env={k:val for k,val in os.environ.items() if not k.startswith(('UNIXNU_','PYTHON','SDKROOT','CPATH','CPLUS_INCLUDE_PATH','LIBRARY_PATH','DYLD_'))}
    env.update(TMPDIR=str(w)+'/',UNIXNU_UNIQUE_CHIP_ID=(R/'Private/chip-id').read_text().strip(),UNIXNU_ROOT=str(w/'UniXNU'),
        UNIXNU_DEVICE=str(w/D/'device'),UNIXNU_UEFI=str(w/D/'v426/uefi'),UNIXNU_SOC_SM8650=str(w/'unixnu-sm8650-common'),
        UNIXNU_LOCAL_MODULES='soc:sm8650='+str(w/'unixnu-sm8650-common'),PYTHONDONTWRITEBYTECODE='1',
        CARGO_NET_OFFLINE='true',CARGO_HOME=str(w/'cargo'),LC_ALL='en_US.UTF-8')
    for name in names:
        print('>>>',name,flush=True)
        call(sys.executable,'-B',v/(name+'.py'),env=env,cwd=w)
def check_lines(directory,manifest):
    count=0
    for line in manifest.read_text().splitlines():
        h,name=line.split('  ',1)
        path=directory/name
        if not path.resolve().is_relative_to(directory.resolve()):raise SystemExit('Unexpected path: '+name)
        with path.open('rb') as f:
            if hashlib.file_digest(f,'sha256').hexdigest()!=h: raise SystemExit('SHA256 mismatch: '+name)
        count+=1
    if not count:raise SystemExit('Missing digests')
    print('PASS',manifest.name,count,'files',flush=True)
def extract(dest):
    check_lines(R,R/'Inputs/BuildBase.sha256')
    call('/usr/bin/tar','-xzf',R/'Inputs/BuildBase.tar.gz','-C',dest)
def tools():
    for x in ('xcrun','xcodebuild','git','codesign','mcopy','mformat','mtype','dtc','llvm-objcopy','llc','cargo','rustup'):
        if not shutil.which(x): raise SystemExit('Missing '+x+' (see README.md)')
    if not Path('/opt/homebrew/opt/llvm/bin/llvm-ar').is_file():raise SystemExit('Need Homebrew LLVM in /opt/homebrew/opt/llvm')
    call('xcodebuild','-version')
    call('xcrun','--sdk','iphoneos','--show-sdk-path')
    call('cargo','+1.98.0','--version')
    toolchain=Path(sp.check_output(['rustc','+1.98.0','--print','sysroot'],text=True).strip())
    if not (toolchain/'lib/rustlib/src/rust/library/std').is_dir():raise SystemExit('Missing rust-src')
def publish(v,label):
    check_lines(v,v/'SHA256SUMS')
    dest=R/'Output'
    dest.mkdir(exist_ok=True)
    out=Path(tempfile.mkdtemp(dir=dest,prefix=label+'-'))
    for line in (v/'SHA256SUMS').read_text().splitlines():
        name=line.split('  ',1)[1]
        shutil.copy2(v/name,out/name)
    for name in ['identities.json','data-check.json','SHA256SUMS']:
        shutil.copy2(v/name,out/name)
    shutil.copytree(v/'evidence',out/'evidence')
    check_lines(out,out/'SHA256SUMS')
    print('Output:',out/'boot.img',flush=True)
def main():
    import argparse
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('mode',nargs='?',default='full',choices=['full','repack','doctor','verify','unpack','cold','uefi','system','ota','audit'])
    args=ap.parse_args()
    if not __debug__: raise SystemExit("Python optimization must be disabled")
    os.environ.update(GIT_ALLOW_PROTOCOL='file',GIT_CONFIG_GLOBAL='/dev/null',GIT_CONFIG_NOSYSTEM='1',RUSTUP_AUTO_INSTALL='0')
    release=R/'Releases/v520'
    if args.mode in ('system','ota','audit'):
        import materials
        materials.run(args.mode)
        return
    if args.mode=='verify':
        check_lines(release,release/'SHA256SUMS')
        check_lines(R,R/'SHA256SUMS')
        return
    if args.mode=='unpack':
        dev=R/'Development'
        dev.mkdir()
        extract(dev)
        (dev/'.expanded').touch()
        print(dev)
        return
    tools()
    if args.mode in ('doctor','uefi'):
        extra = [n for n in ('clang','llvm-lib','llvm-rc','lld-link','make','nasm','iasl') if not shutil.which(n)]
        if extra and args.mode=='uefi': raise SystemExit('Missing UEFI tools: '+', '.join(extra))
        if extra: print('Missing optional UEFI tools:', ', '.join(extra))
    if args.mode=='doctor':return
    check_lines(release,release/'SHA256SUMS')
    with tempfile.TemporaryDirectory(prefix='pad27-',dir='/private/tmp') as tmp:
        w=Path(tmp)
        v=prepare(w)
        try:
            if args.mode=='uefi':
                import uefi_rebuild
                fd=uefi_rebuild.rebuild(w)
                dest=R/'Output'
                dest.mkdir(exist_ok=True)
                out=Path(tempfile.mkdtemp(dir=dest,prefix='uefi-'))
                for f in [fd,w/'fw-build/firmware.log',v/'evidence/uefi.json']:
                    shutil.copy2(f,out/f.name)
                print('Output:',out/fd.name)
                return
            if args.mode in ('full','cold'):
                if args.mode=='cold':
                    import xnu_rebuild
                    xnu_rebuild.rebuild(w)
                run(w,['gen_iris_inputs','build_jobs','build_metal','stage_addon','compile','prelink_check','stage','pack'])
            else:
                for item in release.iterdir():
                    if item.is_file() and item.name not in ('boot.img','boot.json','run.json','SHA256SUMS','payload.img'):
                        shutil.copy2(item,v/item.name)
                shutil.copytree(release/'evidence',v/'evidence',dirs_exist_ok=True)
                payload=v/'work/persistent/payload'
                payload.mkdir(parents=True)
                for ext in ('.json','.img'):
                    shutil.copy2(release/('payload'+ext),payload)
                run(w,['pack'])
                assert (v/'boot.img').read_bytes()==(release/'boot.img').read_bytes(), 'original boot container mismatch'
                print('PASS exact replay of original v520 boot.img')
            publish(v,args.mode)
        except Exception:
            for f in (v/'work').rglob('*.log'):
                if f.name in ['payload-patch.log','link.log','payload.log']:
                    print(f.name, f.read_text(errors='replace')[-1200:],file=sys.stderr)
            raise
        finally:
            os.chdir(R)
if __name__=='__main__':main()
