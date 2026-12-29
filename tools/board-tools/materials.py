"""Offline firmware recovery. All outputs go into a new directory. No device operations."""
from pathlib import Path
import base64, hashlib, json, plistlib, runpy, struct, subprocess, sys, tempfile, tomllib, zipfile

R = Path(__file__).resolve().parents[1]
A = R/'Firmware/Apple/24A446'
O = R/'Firmware/OnePlus'
V = R/'Tools/vendor'
M = 1 << 20
B = 4096

def digest(f):
    with f.open('rb') as src:
        return hashlib.file_digest(src, 'sha256').hexdigest()

def save(f, obj):
    f.write_text(json.dumps(obj, indent=2, sort_keys=True)+'\n')

def ota(out):
    src = O/'ColorOS 14.1.0.602.zip'
    payload = out/'payload.bin'
    with zipfile.ZipFile(src) as z:
        props = dict(x.split('=',1) for x in z.read('payload_properties.txt').decode().splitlines() if '=' in x)
        assert props['ota_target_version'].startswith('OPD2404_')
        h = hashlib.sha256()
        with z.open('payload.bin') as f, payload.open('xb') as dst:
            while buf := f.read(4*M):
                h.update(buf)
                dst.write(buf)
        assert payload.stat().st_size == int(props['FILE_SIZE'])
        assert h.digest() == base64.b64decode(props['FILE_HASH'])
        assert h.hexdigest() == digest(O/'OTA/payload.bin')
        with payload.open('rb') as f:
            assert hashlib.sha256(f.read(int(props['METADATA_SIZE']))).digest() == base64.b64decode(props['METADATA_HASH'])
        for item in z.infolist():
            if item.filename != 'payload.bin':
                with z.open(item) as f:
                    while f.read(4*M): pass
    print('PASS ColorOS ZIP CRC and payload', flush=True)
    names = 'abl dtbo imagefv uefi uefisecapp vbmeta xbl xbl_config bluetooth modem odm vendor'.split()
    rows = json.loads(subprocess.check_output([sys.executable,'-B',V/'extract-stock-partitions.py',payload,'--out',out/'parts',*names]))
    assert [row['name'] for row in rows] == names
    for row in rows:
        name = row['name']+'.img'
        original = O/('Radio/ota-stock' if row['name'] in names[-4:] else 'OTA/out')/name
        assert digest(original) == row['sha256'], name
    report = dict(ota=props['ota_target_version'],zip_sha256=digest(src),payload_sha256=h.hexdigest(),parts=rows)
    assert report == json.loads((O/'OTA/ota.json').read_text()), 'OTA differs from the archived report'
    save(out/'ota.json',report)
    print('PASS 12 stock partitions',flush=True)

def system(out):
    config = json.loads((R/'Inputs/FirstInstall/root.json').read_text())
    images = {'OS':A/'043-68950-668.dmg','SystemOS':A/'043-69086-713.dmg'}
    hashes = {}
    for name, f in list(images.items()):
        meta = json.loads(Path(str(f)+'.json').read_text())
        assert f.stat().st_size == meta['size'] and meta['size'] % B == 0
        h = hashlib.sha256()
        vr = out/(name+'.vroot')
        with f.open('rb') as src, vr.open('xb') as dst:
            while buf := src.read(4*M):
                h.update(buf)
                dst.write(b''.join(hashlib.sha256(buf[i:i+B]).digest() for i in range(0,len(buf),B)))
        assert h.hexdigest() == meta['sha256'], name
        hashes[name] = h.hexdigest()
        hashes[name+'.vroot'] = digest(vr)
        images[name+'.vroot'] = vr
        print('PASS',name,hashes[name+'.vroot'],flush=True)
    hdr = bytearray(B)
    pos = M
    offsets = {}
    for i,(name, f) in enumerate(images.items()):
        unit, kind = (512,1) if i < 2 else (4096,3)
        size = f.stat().st_size
        offsets[name] = pos
        assert size % B == 0
        struct.pack_into('<32sQQII32s',hdr,24+i*128,name.encode(),pos,size,unit,kind,bytes.fromhex(hashes[name]))
        pos = (pos+size+M-1)//M*M
    assert pos == config['root_bytes']
    struct.pack_into('<8sIIQ',hdr,0,b'SHNGROOT',2,4,pos)
    hdr[-32:] = hashlib.sha256(hdr[:-32]).digest()
    (out/'root.header').write_bytes(hdr)
    writer = runpy.run_path(str(V/'make-userdata-full.py'))['Writer']
    tmp = out/'userdata-root.simg.partial'
    w = writer(str(tmp),config['userdata_bytes']//B)
    w.data(hdr)
    for name,f in images.items():
        gap = offsets[name]//B-w.blocks
        assert gap >= 0
        if gap: w.zeros(gap)
        with f.open('rb') as src:
            while buf := src.read(8*M): w.data(buf)
    w.zeros(w.total-w.blocks)
    w.close()
    sha = digest(tmp)
    assert w.chunks == config['chunks'] and sha == config['sha256'], (w.chunks,sha)
    tmp.rename(out/'userdata-root.simg')
    save(out/'system.json',dict(config, image_sha256=hashes,offsets=offsets, header_sha256=hashlib.sha256(hdr).hexdigest()))
    print('PASS system',sha,flush=True)

def run(mode):
    dest = R/'Output'
    dest.mkdir(exist_ok=True)
    out = Path(tempfile.mkdtemp(dir=dest,prefix=mode+'-'))
    print(out, flush=True)
    {'system':system,'ota':ota,'audit':audit}[mode](out)

def audit(out):
    profile = tomllib.loads((A/'profile.toml').read_text())
    cfg = profile['ipsw']
    package = A/Path(cfg['url']).name
    assert package.stat().st_size == 11654176243
    known = {}
    for f in [*A.glob('*.aea.json'),*A.glob('*.trustcache.json')]:
        meta = json.loads(f.read_text())
        known[meta['member']] = meta['sha256']
    assert len(known) == 5
    checked = {}
    with zipfile.ZipFile(package) as z:
        manifest = plistlib.loads(z.read('BuildManifest.plist'))
        assert manifest['ProductBuildVersion'] == cfg['build'] == '24A446'
        assert manifest['ProductVersion'] == cfg['version']
        assert cfg['product'] in manifest['SupportedProductTypes']
        matches = [x for x in manifest['BuildIdentities']
                   if x['Info']['DeviceClass'].lower() == cfg['device_class']
                   and int(x['ApBoardID'],0) == cfg['board_id']
                   and int(x['ApChipID'],0) == cfg['chip_id']]
        assert matches
        target = matches[0]['Manifest']
        components = {k:target[k]['Info']['Path'] for k in ['KernelCache','DeviceTree','OS','Cryptex1,SystemOS'] if k in target}
        assert {'KernelCache','DeviceTree','OS'} <= components.keys()
        selected = {'BuildManifest.plist','Restore.plist',*components.values(),*known}
        selected.update(n for n in z.namelist() if n.lower().endswith(('.dmg','.aea')))
        assert selected <= set(z.namelist()), selected-set(z.namelist())
        items = z.infolist()
        assert len(set(z.namelist())) == len(items)
        for item in items:
            n = item.filename
            if n not in selected:
                with z.open(item) as f:
                    while f.read(4*M): pass
                continue
            dest = out/n
            assert dest.resolve().is_relative_to(out.resolve())
            dest.parent.mkdir(parents=True,exist_ok=True)
            h = hashlib.sha256()
            with z.open(item) as f:
                if n in known:
                    while buf := f.read(4*M): h.update(buf)
                    assert h.hexdigest() == known[n] == digest(A/Path(n).name), n
                else:
                    with dest.open('xb') as dst:
                        while buf := f.read(4*M):
                            h.update(buf)
                            dst.write(buf)
            checked[n] = dict(sha256=h.hexdigest(),bytes=item.file_size)
        print('PASS all IPSW members CRC',len(items),flush=True)
    kernel_sha = digest(A/'kernelcache.decompressed')
    assert kernel_sha == profile['kernel']['prelink']['kernelcache_sha256']
    report = dict(product=cfg['product'],version=cfg['version'],build=cfg['build'],device_class=cfg['device_class'],
                  url=cfg['url'],ipsw_bytes=package.stat().st_size,ipsw_sha256=digest(package),
                  zip_crc_members=len(items),components=components,checked=checked,kernel_sha256=kernel_sha)
    expected = json.loads((A/'ipsw.json').read_text())
    assert report == expected, 'IPSW differs from the archived report'
    save(out/'ipsw.json',report)
    print('PASS IPSW',report['ipsw_sha256'],flush=True)
