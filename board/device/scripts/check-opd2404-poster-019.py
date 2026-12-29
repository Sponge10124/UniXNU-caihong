#!/usr/bin/env python3
"""Replay actual cache filename grammar against the production C helper, offline."""
import itertools
from pathlib import Path
import subprocess
import sys
import tempfile

package = Path(__file__).resolve().parents[1]/'package'
uid = '12345678-ABCD-1234-ABCD-0123456789AB'
conf = '87654321-1234-ABCD-1234-0123456789AB'
base = '/var/mobile/Containers/Data/Application/' + uid
cache = base+'/Library/Caches/MappedImageCache/PBFPosterSnapshotReservation global cache/'
tmp = '/private'+base+'/tmp/'
kinds = ('SWITCHER_FLOATING_LAYER_FULLQUALITY','SWITCHER_UNLOCKED_FULLQUALITY',
         'SWITCHER_FULLQUALITY','EDITING_CONFIRMATION','GALLERY_WITH_COMPLICATIONS')
stores = ('%2FLibrary%2FApplication Support%2FPRBPosterExtensionDataStore%2F61%2FExtensions',
          '%2Ftmp%2FPFTemporaryDirectory')
providers = ('com.apple.PhotosUIPrivate.PhotosPosterProvider','com.apple.MercuryPoster')
color = 'a0B2'*16
nonce = '.Qw8Rx7'
def key(prefix,store,provider,kind,pose):
    return (prefix+base.replace('/','%2F')+store+'%2F'+provider+'%2Fconfigurations%2F'+conf+
            '%2Fversions%2F0%2FSNAPSHOT_'+kind+'-dC(b[{{0, 0}, {1060, 1500}}]-s[2.000000]-o['+
            str(pose)+']-ui[1]-ax[0]-s[0])-cP('+color+').atx.cpbitmap')

keys = [key(*params) for params in itertools.product(('', '%2Fprivate'),stores,providers,kinds,range(1,5))]
src = keys[0]
keys.extend((src.replace('61%2FExtensions', '12345678%2FExtensions'),
             src.replace(conf, uid), src.replace(color, '4'*64),
             src.replace('0%2FSNAPSHOT','12345678%2FSNAPSHOT')))
pairs = [(cache+k,tmp+k+nonce) for k in keys]
ok = [item for pair in pairs for item in pair]+[tmp+src+'.A00000']
dest,stage = pairs[0]
bad = [dest[:i] for i in range(len(dest))]+[stage[:i] for i in range(len(stage))]
bad += [dest+'/',dest+'/other',dest[1:],dest.replace('/Caches/','/Caches/../'),
        dest.replace(uid,conf,1),dest.replace(conf,conf.lower()),dest.replace('1060','1500'),
        dest.replace('o[1]','o[5]'),dest.replace('61%2F','123456789%2F'),
        dest.replace(providers[0],'com.other.Provider'),dest.replace(color,'g'*64),
        dest.replace('cache/','cache2/'),dest+nonce,stage+'.',stage[:-1]+'#',
        tmp+'not-a-snapshot', '/'+('a'*1023), dest.ljust(1024,'a'),dest.ljust(1050,'a')]
assert set(ok).isdisjoint(bad)
fixture = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "OpdPosterCache019.h"
int main(void) {
    char line[2048];
    while (fgets(line,sizeof(line),stdin)) {
        char *src=line+1;
        size_t n=strcspn(src,"\n");
        assert(src[n]=='\n');
        src[n]=0;
        char *buf=malloc(n+1);
        assert(buf);
        memcpy(buf,src,n+1);
        size_t m=opd_poster_key019(buf,n);
        assert(m==strlen(buf));
        if (line[0]=='1') {
            assert(m<n && m<400);
            char *leaf=strrchr(buf,'/');
            assert(leaf && leaf-buf==strrchr(src,'/')-src);
            assert(memcmp(buf,src,leaf-buf+1)==0 && strlen(leaf+1)<=255);
            assert(opd_poster_key019(buf,m)==m);
            puts(leaf+1);
        } else {
            assert(m==n && memcmp(buf,src,n+1)==0);
        }
        free(buf);
    }
    return 0;
}
"""
with tempfile.TemporaryDirectory() as tmpdir:
    binary = Path(tmpdir)/'poster'
    subprocess.run(['xcrun','--sdk','macosx','clang','-std=c11','-O1','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all','-x','c','-','-o',binary,
                    '-I',package],input=fixture,text=True,check=True)
    data = ''.join('1'+v+'\n' for v in ok)+''.join('0'+v+'\n' for v in bad)
    result = subprocess.check_output([binary],input=data,text=True).splitlines()
assert len(result)==len(set(result))==len(ok)
for pos in range(0,len(pairs)*2,2):
    assert result[pos].endswith('.atx.cpbitmap') and result[pos+1]==result[pos]+nonce
assert result[-1]==result[0]+'.A00000'
print(f'PASS 019 poster key pairs={len(pairs)}, excluded={len(bad)}, distinct names, directory and temp nonce intact')
if len(sys.argv)==2:
    out=Path(sys.argv[1])
    lookup=(out/'work/vfs_lookup.c').read_text()
    assert (out/'work/OpdPosterCache019.h').read_bytes()==(package/'OpdPosterCache019.h').read_bytes()
    assert lookup.count('opd_poster_key019(')==1
    assert lookup.index('error = copyinstr(')<lookup.index('UIO_SEG_IS_USER_SPACE(ndp->ni_segflg) && cnp->cn_pnbuf[0]')<lookup.index('strcmp(poster_name, "PosterBoard")')<lookup.index('opd_poster_key019(')<lookup.index('error = mac_vnode_check_lookup_preflight')
    for artifact in (out/'work/vfs_lookup.o',out/'kernel.macho'):
        assert b'cai-poster19: bytes=' in artifact.read_bytes()
    print('PASS 019 PosterBoard process and user path gates, staged lookup object and linked kernel')
