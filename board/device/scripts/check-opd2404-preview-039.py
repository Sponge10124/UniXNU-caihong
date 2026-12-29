#!/usr/bin/env python3
"""Synthetic gallery, crop, and compositor tests. No extracted user pixels."""
from pathlib import Path
import json,runpy,sys,tempfile,subprocess as sp
if not __debug__ or len(sys.argv)>2: raise SystemExit("use assertions and optionally a build dir")
scripts=Path(__file__).resolve().parent
md=scripts.parents[2]/"metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2"
mm=(md/"NativeAdrenoMetalV2.mm").read_text()
assert 'enc->_opdHome039 = {};' in mm and '_vertexBuffersDirty = posterBinding036;' in mm
source = """
#include <cassert>
#include <cmath>
#include "OpdPreview039.h"
""" + mm[mm.index("static bool opdGalleryTurn036("):mm.index("#if OPD_RUNTIME_038\n// 22G100 PosterBoard generated")] + """
using namespace opdpreview039;
void quad(uint8_t *v, float x, float y, float w, float h) {
    const float xy[4][2]={{0,0},{1,0},{1,1},{0,1}};
    for(unsigned i=0;i<4;++i){
        float pos[]={x+xy[i][0]*w,y+xy[i][1]*h};
        memcpy(v+48*i,pos,8);memcpy(v+48*i+16,xy[i],8);
    }
}
int main(){
    uint8_t v[192]{};
    const uint32_t idx[]={0,1,2,0,2,3};
    Card lock{},home{},out{};
    quad(v,1922,355,534,377);
    assert(rectangle(v,sizeof v,idx,home));
    quad(v,1372,355,534,377);
    assert(rectangle(v,sizeof v,idx,lock));
    assert(pose(0,false,lock,home)==3 && pose(0,false,lock,{})==0);
    assert(!pose(0,false,home,lock) && !pose(0,true,lock,home));
    assert(pose(4,false,lock,{})==4 && pose(3,false,lock,{})==3);
    assert(!pose(2,false,lock,home) && !pose(4,true,lock,home));
    Card previous=home; previous.y+=5;
    assert(!pose(0,false,lock,previous));
    assert(!rectangle(v,191,idx,out));
    for(unsigned i=0;i<6;++i){
        uint32_t bad[6];memcpy(bad,idx,sizeof bad);bad[i]=4;
        assert(!rectangle(v,192,bad,out));bad[i]=idx[(i/3)*3+(i+1)%3];
        assert(!rectangle(v,192,bad,out));
    }
    for(unsigned j=0;j<4;++j){
        float bad=NAN;
        unsigned off=j*48+16;
        memcpy(v+off,&bad,4);assert(!rectangle(v,192,idx,out));
        quad(v,1372,355,534,377);
        bad=.1f;memcpy(v+off,&bad,4);assert(!rectangle(v,192,idx,out));
        quad(v,1372,355,534,377);
        bad=INFINITY;memcpy(v+off-16,&bad,4);assert(!rectangle(v,192,idx,out));
        quad(v,1372,355,534,377);
    }
    assert(opdGalleryTurn036(3,1000,707,v));
    const float expected[][2]={{1,0},{1,1},{0,1},{0,0}};
    for(unsigned i=0;i<4;++i) assert(!memcmp(v+48*i+16,expected[i],8));
    assert(!rectangle(v,192,idx,out));
    quad(v,0,0,3000,2120);assert(!rectangle(v,192,idx,out));
    quad(v,0,0,377,534);assert(!rectangle(v,192,idx,out));
    quad(v,0,0,534,534);assert(!rectangle(v,192,idx,out));
    quad(v,0,0,900,636);assert(rectangle(v,192,idx,out));
    assert(!pose(0,false,out,{915,0,900,636}));
}
"""
with tempfile.TemporaryDirectory() as d:
    exe=Path(d)/'preview'
    sp.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-Wall','-Wextra','-Werror','-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all','-x','c++','-I',md,'-','-o',exe],input=source,text=True,check=True)
    sp.run([exe],check=True)
summarize=runpy.run_path(str(scripts/'report-opd2404-22G100.py'))['summarize']
d=summarize(['kernel.development[0] cai-stall39: windows=1 polls=60339 phase=1',
 'kernel.development[0] cai-stall39: timer=1/2/3/0/5/6/7/8',
 'kernel.development[0] cai-stall39: idle=0/2/3/4/5/6/7/8',
 'backboardd[58] nm-opd-card39: kind=4 w=534 h=377 pose=3 applied=1 n=2 private=991',
 'backboardd[58] nm-opd-card-src39: home=1 attrs=3 fmt=80 io=1 n=3'])['last_driver_fields']
assert d['cai-stall39']['phase']=='1' and d['cai-stall39-timer']['timer']=='1/2/3/0/5/6/7/8'
assert d['cai-stall39-idle']['idle']=='0/2/3/4/5/6/7/8' and 'private' not in json.dumps(d)
assert d['nm-opd-card39-4']['applied']=='1' and d['nm-opd-card-src39-1']['io']=='1'
if len(sys.argv)>1:
    plugin=(Path(sys.argv[1])/'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal').read_bytes()
    assert all(k in plugin for k in (b'nm-opd-card39:',b'nm-opd-card-src39:',b'nm-opd-poster38:'))
print('PASS 039 paired and isolated cards, UV, crop, mirror, index, bad coordinates, eight-core report')
