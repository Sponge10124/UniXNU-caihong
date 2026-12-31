"""Recompile all v520 XNU link inputs using the shipped generated headers and recipes."""
from pathlib import Path
import sys,json,subprocess,os,concurrent.futures
from build import T,D

# The Clang compilation database omits the post-compile segment moves.
# Match the original 24A446 object layout for hibernation, KLD and constructors.
HIB_OBJECTS = {
    'osfmk/DEVELOPMENT/'+name+'.o' for name in (
        'bcopy','bzero','cc_clear','cc_dit','ccdigest_final_64be','ccdigest_init',
        'ccdigest_update','cchmac','cchmac_final','cchmac_init','cchmac_update',
        'ccsha256_K','ccsha256_initial_state','memset_s','sha256_compress_arm64')
}
MOVES = {name:[('__TEXT','__HIB')] for name in HIB_OBJECTS}
MOVES['libsa/DEVELOPMENT/bootstrap.cpo'] = [('__TEXT','__KLD'),('__DATA','__KLDDATA')]
MOVES['lastkernelconstructor.o'] = [('__DATA','__LASTDATA_CONST')]

def rebuild(w):
    o=w/T/'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837'
    objs=list(map(Path,(o/'link.filelist').read_text().splitlines()))+[o/x for x in ('lastkerneldataconst.o','lastkernelconstructor.o','nonlto.o','version.o')]
    assert len(set(objs))==len(objs)==1071
    assert MOVES.keys() <= {str(f.relative_to(o)) for f in objs}
    sys.path.insert(0,str(w/D/'v499'))
    import mach_compare
    out=w/'new-xnu'
    out.mkdir(exist_ok=True)
    prefix=(w/'original-prefix').read_text()
    # Generated sanitizer rules contain absolute source paths. Keep their original scope.
    for policy in (o.parent/'san').glob('*denylist-arm64'):
        policy.write_bytes(policy.read_bytes().replace(os.fsencode(prefix)+b'/',os.fsencode(w)+b'/'))
    env={k:v for k,v in os.environ.items() if not k.startswith(('SDKROOT','CPATH','CPLUS_INCLUDE_PATH','LIBRARY_PATH','DYLD_'))}
    env.update(TMPDIR=str(w)+'/',ZERO_AR_DATE='1')
    def compile_item(obj):
        dst=out/obj.relative_to(o)
        dst.parent.mkdir(exist_ok=True,parents=True)
        entry=json.loads(Path(str(obj)+'.json').read_text().strip().rstrip(','))
        cwd=Path(entry['directory'])
        src=(cwd/entry['file']).resolve()
        args=entry['arguments'].copy()
        assert src.is_relative_to(w) and src.is_file() and cwd.is_relative_to(w)
        assert Path(args[0]).name=='clang' and args.count('-o')==1 and '-c' in args
        assert '-MJ' not in args and '-MF' not in args
        args[args.index('-o')+1]=str(dst)
        args.extend(['-ffile-prefix-map='+str(w)+'='+prefix,'-fdebug-prefix-map='+str(w)+'='+prefix])
        r=subprocess.run(args,cwd=cwd,env=env,stderr=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
        if r.returncode:return str(obj.relative_to(o)),{'error':r.stderr[-1300:]}
        rel=str(obj.relative_to(o))
        for old,new in MOVES.get(rel,[]):
            tmp=dst.with_suffix('.renamed')
            subprocess.run([o.parent/'SETUP/setsegname/setsegname','-s',old,'-n',new,
                            '-o',tmp,dst],check=True,cwd=cwd,env=env)
            tmp.replace(dst)
        if rel in MOVES:
            assert dst.read_bytes()==obj.read_bytes(), 'post-compile segment mismatch: '+rel
        if dst.read_bytes()==obj.read_bytes():return str(obj.relative_to(o)),[]
        diff=mach_compare.equal(obj,dst)
        return str(obj.relative_to(o)),diff
    changed={}
    with concurrent.futures.ThreadPoolExecutor(6) as pool:
        for n,(name,state) in enumerate(pool.map(compile_item,objs),1):
            if state:changed[name]=state
            if n%100==0:print('XNU',n,'/',len(objs),'differences',len(changed),flush=True)
    failed=sum(isinstance(v,dict) for v in changed.values())
    result={'segment_rewrites':sorted(MOVES),'total':len(objs),'failed':failed,'changed':changed}
    (w/D/'v520/evidence/xnu-rebuild.json').write_text(json.dumps(result,indent=2,sort_keys=True)+'\n')
    print('XNU',len(objs),'failed',failed,'different',len(changed),flush=True)
    if failed:raise SystemExit('XNU compile failure: '+str(next(x for x in changed.values() if isinstance(x,dict))))
    return result
if __name__=='__main__':rebuild(Path(sys.argv[1]))
