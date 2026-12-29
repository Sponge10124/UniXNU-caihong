#!/usr/bin/env python3
"""Replay the exact local preview metadata reader against CoreFoundation."""
from pathlib import Path
import subprocess
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("use assertions and optionally supply the build directory")
root = Path(__file__).resolve().parents[3]
mm = (root / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm").read_text()
start = mm.index("static unsigned opdTargetTag037(")
code = r"""
#include <CoreFoundation/CoreFoundation.h>
#include <cassert>
#include <cstring>
#include <string>
#include <cstdint>
""" + mm[start:mm.index("#endif", start)] + r"""
static unsigned read(const std::string &s) {
    auto str=CFStringCreateWithBytes(nullptr,(const UInt8 *)s.data(),s.size(),kCFStringEncodingUTF8,false);
    assert(str);
    auto result=opdTargetTag037(str);
    CFRelease(str);
    return result;
}
int main() {
    assert(!opdTargetTag037(nullptr) && !opdTargetTag037(kCFBooleanTrue));
    for (auto group : {"SNAPSHOT_GALLERY_WITH_COMPLICATIONS","SNAPSHOT_SWITCHER_FULLQUALITY"}) {
        const std::string leaf=std::string(group)+"-dC(b[{{0, 0}, {1060, 1500}}]-s[2.000000]-o[";
        const std::string tail="]-ui[1]-ax[0]-s[0])-cP(abc).atx.cpbitmap";
        for (unsigned i=1;i<=4;++i) {
            const std::string name = leaf + std::to_string(i) + tail;
            for (auto prefix: {"", "tmp/", "a%2Fversions%2F0%2F"}) assert(read(prefix+name)==i);
            assert(!read("other"+name) && !read(name+"-o[3]") && !read(name+name));
            assert(!read(name+"/foo") && !read(std::string(1024,'X')+"/"+name));
            assert(!read(name+std::string(1,0)+"-o[4]"));
            assert(opdTargetPose037(i,i)==i && opdTargetPose037(i,0)==i && opdTargetPose037(0,i)==i);
            for(unsigned j=1;j<=4;++j) if(i!=j) assert(!opdTargetPose037(i,j));
        }
        assert(!read(leaf+"1"));
        for(auto suffix : {"", "11", "0", "5", "-1", "X", "4]-ui[4"}) assert(!read(leaf+suffix+tail));
    }
    assert(!read("EXIF-o[3]-ui[1]") && !read("SNAPSHOT_LOCK-o[2]-ui[1]"));
    assert(!opdTargetPose037(0,0) && !opdTargetPose037(5,2) && !opdTargetPose037(2,5));
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "tag-test"
    subprocess.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++20", "-x", "c++",
                    "-fblocks", "-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    "-", "-framework", "CoreFoundation", "-o", exe], input=code, text=True, check=True)
    subprocess.run([exe], check=True)
if len(sys.argv) == 2:
    out = Path(sys.argv[1])
    plugin = (out / "work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal").read_bytes()
    assert b"nm-opd-poster37:" in plugin and b"kern.opd_poster_pose036" not in plugin
    assert b"opd_poster_pose036" not in (out / "kernel.macho").read_bytes()
    assert "opd_mark036(" not in (out / "work/vfs_lookup.c").read_text()
print("PASS 037 explicit preview tags, conflict, missing, EXIF, truncation and bounds")
