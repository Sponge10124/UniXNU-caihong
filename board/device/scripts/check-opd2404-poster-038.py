"""Replay the 037 unlabelled PosterBoard passes using the actual quad and UV logic."""
from pathlib import Path
import sys, subprocess, tempfile
if not __debug__ or len(sys.argv)>2: raise SystemExit("use assertions and optionally a build dir")
p=Path(__file__).resolve().parents[3]/'metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm'
s=p.read_text()
def section(a,b):
    i=s.index(a)
    return s[i:s.index(b,i)]
source=r"""
#include <CoreFoundation/CoreFoundation.h>
#include <cstring>
#include <cstdint>
#include <cassert>
#define OPD_RUNTIME_038 1
""" + section('static unsigned opdTargetTag037(', '#endif') + section('static bool opdGalleryQuad036(', 'static __attribute__((noinline)) bool opdGalleryPreview036(')+r"""
int main(){
    const auto unlocked=CFSTR("SNAPSHOT_SWITCHER_UNLOCKED_FULLQUALITY-dC(b[{{0, 0}, {1060, 1500}}]-s[2.000000]-o[4]-ui[2]-ax[0]-s[0])");
    assert(opdTargetTag037(unlocked)==4);
    assert(!opdUnknownSnapshot038(unlocked,4));
    assert(opdUnknownSnapshot038(CFSTR("SNAPSHOT_BAD"),0));
    assert(!opdUnknownSnapshot038(nullptr,0));
    assert(!opdUnknownSnapshot038(CFSTR("PosterBoard"),0));
    assert(opdUnknownSnapshot038(kCFBooleanTrue,0));
    const unsigned idx[]={0,1,2,0,2,3};
    for(unsigned pass=0;pass<5;++pass){
        const unsigned w=pass?1000:707,h=pass?707:1000,pitch=pass?4032:2880;
        uint8_t in[192]{},out[192]{};
        const float xy[4][2]={{0,0},{1,0},{1,1},{0,1}};
        for(int k=0;k<4;++k){
            const float pos[]={xy[k][0]*w,xy[k][1]*h};
            memcpy(in+48*k,pos,8);memcpy(in+48*k+16,xy[k],8);
        }
        assert(opdGalleryQuad036(in,192,idx,w,h,out));
        assert(opdTargetPose037(0,0)==0);
        const unsigned pose=opdGalleryPose038(0,0,w,h,pitch,80,4,false);
        assert(pose==(pass?3u:0u));
        assert(opdGalleryTurn036(pose,w,h,out)==bool(pass));
        for(int k=0;k<4;++k){
            assert(!memcmp(out+48*k+16,xy[(k+int(bool(pass)))%4],8));
            assert(!memcmp(in+48*k+16,xy[k],8));
        }
        if(pass)assert(!opdGalleryQuad036(out,192,idx,w,h,in));
    }
    assert(!opdGalleryPose038(0,0,1000,707,4032,80,4,true));
    assert(!opdGalleryPose038(0,0,1000,707,4096,80,4,false));
    assert(!opdGalleryPose038(0,0,1000,707,4032,80,5,false));
    assert(!opdGalleryPose038(0,0,1000,707,4032,115,4,false));
    assert(!opdGalleryPose038(3,4,1000,707,4032,80,4,false));
    assert(opdGalleryPose038(0,4,1000,707,4032,80,4,false)==4);
}
"""
with tempfile.TemporaryDirectory() as d:
    exe=Path(d)/"poster"
    subprocess.run(["xcrun","--sdk","macosx","clang++","-std=c++20","-x","c++","-fblocks","-O1",
                    "-fsanitize=address,undefined","-fno-sanitize-recover=all","-","-framework","CoreFoundation","-o",exe],
                   input=source,text=True,check=True)
    subprocess.run([exe],check=True)
if len(sys.argv)>1:
    assert b'nm-opd-poster38:' in (Path(sys.argv[1])/'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal').read_bytes()
print("PASS 038 PosterBoard 037 replay, tagged reverse, conflict, already transformed, malformed and other target exclusions")
