"""Offline build of the board firmware from the v426 Mu and DarwinBoot snapshots."""
from pathlib import Path
from types import SimpleNamespace
import sys,tomllib,os,shutil,hashlib,json
from build import R,T,D,call

def rebuild(w):
    u=w/D/'v426/uefi'
    board=tomllib.loads((w/D/'device/board.toml').read_text())
    oldfd=u/board['firmware']['fd'].format(target='DEBUG')
    oldfd.unlink(missing_ok=True)
    call('/usr/bin/tar','-xzf',R/'Reference/UEFI-source.tar.gz','-C',w)
    call('/usr/bin/tar','-xzf',R/'Firmware/Board/Caihong-binaries.tar.gz','-C',w)
    darwin=w/D/'v426/DarwinBoot'
    assert 'SIZE_32MB' in (darwin/'DarwinBootPkg/Driver/DarwinBoot.c').read_text()
    target=w/T/'drivers/DarwinBoot'
    assert target.is_symlink() and target.resolve().is_relative_to(w)
    target.unlink()
    target.symlink_to(darwin)
    sys.path.insert(0,str(w/'UniXNU/scripts'))
    from unixnu import firmware
    fw=board['firmware']
    fw['submodules']=[]
    logs=w/'fw-build'
    logs.mkdir(exist_ok=True)
    ctx=SimpleNamespace(board=board,args=SimpleNamespace(skip_preflight=False),device=w/D/'device',jobs=6,tree=w/T,logs=logs,work=logs,option=lambda *args: None)
    os.environ.update(SOURCE_DATE_EPOCH='1796907396',GIT_ALLOW_PROTOCOL='file',TMPDIR=str(w)+'/')
    # The snapshot is exported without git metadata. The original epoch is pinned above.
    git=firmware.git
    firmware.git=lambda repo,*args:'1796907396' if args==('log','-1','--format=%ct') else git(repo,*args)
    try:
        fd=firmware.build(ctx,{},u,w/'UniXNU/out/feeds/mu_basecore-8f10084c')
    except Exception:
        log=logs/'firmware.log'
        if log.exists():print(log.read_text(errors='replace')[-1400:],file=sys.stderr)
        raise
    raw=fd.read_bytes()
    reference=(R/'Firmware/Board/SILICIUM_UEFI.fd').read_bytes()
    assert len(raw)==len(reference)==3145728
    report=dict(sha256=hashlib.sha256(raw).hexdigest(),equal_to_v426=raw==reference,bytes=len(raw))
    (w/D/'v520/evidence/uefi.json').write_text(json.dumps(report,indent=2)+'\n')
    print('UEFI',report,flush=True)
    return fd
if __name__=='__main__':rebuild(Path(sys.argv[1]))
