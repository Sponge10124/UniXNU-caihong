#!/usr/bin/env python3
"""Exercise actual whole-view reuse and discard handling, including alias rejects."""
import ast
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("usage: check-opd2404-frame-028.py [build-dir]")
here=Path(__file__).resolve()
metal=here.parents[3]/'metal/NativeMetal-fuxi'
objc=metal/'objc/NativeAdrenoMetalV2'
mm=(objc/'NativeAdrenoMetalV2.mm').read_text()
fixture=ast.parse(here.with_name("check-opd2404-display-027.py").read_text())
code, = [ast.literal_eval(n.value) for n in fixture.body if isinstance(n,ast.Assign)
         and isinstance(n.targets[0],ast.Name) and n.targets[0].id=="code"]
code=code.replace('_parentTexture=false,','').replace('Desc *_desc;', 'Desc *_desc; NMV2Texture *_parentTexture=nullptr;')
code+="""
enum {NM_STORE_ACTION_DONT_CARE=11,NM_STORE_ACTION_STORE_AND_MULTISAMPLE_RESOLVE=12};
"""
def extract(begin,end):
    assert mm.count(begin)==1,begin
    offset=mm.index(begin)
    return mm[offset:mm.index(end,offset)].replace("__unsafe_unretained ","").replace("->_desc.","->_desc->")
for key in ('static inline bool opdPanelFrame020(', 'static inline bool opdArmFirstClear023('):
    code+=extract(key,'\n}')+'\n}\n'
code+=extract('static NMV2Texture *opdReuseOwner028(', '// Report original loads')
code+='template<class Color>\n'+extract("static unsigned opdReuseClear027(", "\n}")+"\n}\n"
code+=r"""
int main(){
    for (auto size: {Desc{2120,3000}, Desc{3000,2120}, Desc{636,900}, Desc{1350,3000}}){
        auto w=size.width,h=size.height;
        NMV2Texture root{&size}, middle{&size}, view{&size};
        middle._parentTexture=&root;
        view._parentTexture=&middle;
        Color c{};
        // Old first-use-only selection cannot reach the parent on reuse.
        assert(!opdReuseClear027(c,&view,&view,w,h,true));
        assert(opdReuseOwner028(&view)==&root);
        assert(opdReuseClear027(c,&view,opdReuseOwner028(&view),w,h,true)==1);
        assert(c.load_action==NM_LOAD_ACTION_CLEAR);
        for (auto v:c.clear_value) assert(v==0);
        c.store_action=NM_STORE_ACTION_DONT_CARE;
        assert(opdKeepFirst028(c));
        c.store_action=NM_STORE_ACTION_STORE;
        assert(!opdKeepFirst028(c));
        for(auto a:{NM_LOAD_ACTION_LOAD,NM_LOAD_ACTION_CLEAR}){
            c=Color{}; c.load_action=a;
            assert(!opdReuseClear027(c,&view,opdReuseOwner028(&view),w,h,true));
            assert(c.load_action==unsigned(a) && c.clear_value[0]==1);
        }
        for(int i=0;i<12;i++){
            auto bad=middle;
            view._parentTexture=&bad;
            switch(i){
            case 0:bad._parentTexture=&view;break;
            case 1:bad._aliasable=true;break;
            case 2:bad._baseMipLevel=1;break;
            case 3:bad._baseArrayLayer=1;break;
            case 4:bad._bufferOffset=1;break;
            case 5:bad._gpuReadOnly=true;break;
            case 6:bad._bytesPerRow++;break;
            case 7:bad._layout++;break;
            case 8:bad._res.size_bytes--;break;
            case 9:bad._res.gpu_va++;break;
            case 10:bad._nmPixelFormat++;break;
            case 11:bad._iosurfacePlane=1;break;
            }
            assert(!opdReuseOwner028(&view));
        }
    }
}
"""
assert mm.index('opdReuseOwner028(colorTextures[i])') < mm.index('opdReuseKind = opdReuseClear027(')
assert mm.index('if (ct && ct->_needsGpuClearOnFirstUse && !opdKeepFirst028')>mm.index('// Keep the first-use clear armed')
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'frame'
    subprocess.run(['xcrun','--sdk','macosx','clang++','-std=c++20','-O1','-Werror',
        '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I',objc,
        '-I',metal/'cpp/air-to-nir/include','-x','c++','-','-o',exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
if len(sys.argv)==2:
    lib=Path(sys.argv[1])/'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal'
    assert b'nm-opd-load28:' in lib.read_bytes()
print('PASS 028 reuse after first use, discard retention, explicit LOAD/CLEAR and 48 invalid view cases')
