#!/usr/bin/env python3
"""Offline posture, alias, portrait region and CPU policy checks for 22G100/014."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Run with assertions and optionally one build directory")
root = Path(__file__).resolve().parents[3]
metal = root / "metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2"
drivers = root / "drivers/opd2404-src"
with tempfile.TemporaryDirectory() as tmp:
    binary = Path(tmp) / "runtime"
    sp.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-O1",
            "-I", metal, "-I", drivers, "-x", "c++", "-", "-o", binary], text=True, check=True, input=r"""
#include "OpdOrientation.h"
#include "OpdUiCadence.h"
#include "OpdFrameState.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
uint64_t sample(int x,int y,int z) {
    return uint16_t(x) | (uint64_t(uint16_t(y))<<16) | (uint64_t(uint16_t(z))<<32);
}
int main() {
    const auto up=sample(60,-40,-984), down=sample(0,0,990);
    const auto tilt=sample(650,0,-750);
    OpdOrientation a;
    for(unsigned t=1;t<501;t+=25) assert(!a.next(up,t,1000));
    assert(a.next(up,501,1000)==1 && a.bootstrap);
    assert(!a.next(tilt,501,1000));
    for(unsigned t=526;t<601;t+=25) assert(!a.next(tilt,t,1000));
    assert(a.next(tilt,601,1000)==4 && !a.bootstrap);
    for(unsigned t=626;t<701;t+=25) assert(!a.next(up,t,1000));
    assert(a.next(up,701,1000)==5 && !a.bootstrap);
    OpdOrientation b;
    unsigned result=0;
    for(unsigned t=1;t<=90001;t+=25) result=b.next(up,t,1000);
    assert(result==5 && !b.bootstrap);
    OpdOrientation c;
    for(unsigned t=1;t<=101;t+=25) result=c.next(down,t,1000);
    assert(result==6 && !c.bootstrap);
    for(auto v : {sample(0,-1000,0),sample(0,1000,0),sample(-650,0,-750),tilt,up,down}) {
        static unsigned axis=1;
        assert(OpdOrientation::classify(v)==axis++);
    }
    for(auto v : {sample(700,700,0), sample(0,0,0), sample(-32768,-32768,-32768),sample(0,1550,0)})
        assert(!OpdOrientation::classify(v));
    for(unsigned t=1000;t<2000;t+=175) assert(!c.next(tilt,t,1000));
    assert(!c.next(tilt,3000,0));
    puts("PASS 014 flat boot, six poses, tilted stand, gaps, ambiguous motion and expiry");
    OpdOrientation r;
    for(unsigned t=1;t<=90001;t+=25) result=r.next(tilt,t,1000,false,1);
    assert(result==4 && !r.resumeEdge());
    for(unsigned t=90026;t<90101;t+=25) assert(!r.next(tilt,t,1000,false,2));
    assert(r.next(tilt,90101,1000,false,2)==4 && r.resumeEdge());
    // A failed report must not consume the only wake edge.
    assert(r.next(tilt,90126,1000,false,2)==4 && r.resumeEdge());
    r.sent();
    assert(!r.resumeEdge());
    assert(r.next(tilt,90151,1000,true,2)==4 && !r.resumeEdge());
    for(unsigned t=90176;t<=90251;t+=25) result=r.next(tilt,t,1000,false,2);
    assert(result==4 && r.resumeEdge());
    r.sent();
    assert(!r.next(tilt,90600,1000,false,2));
    for(unsigned t=90625;t<=90675;t+=25) result=r.next(tilt,t,1000,false,2);
    assert(result==4 && r.resumeEdge());
    r.sent();
    assert(!r.resumeEdge());
    puts("PASS 014 wake generation, same orientation, sample gap and report retry");
    assert(opdLinearPanel(true,0x42475241,3000,2120,12032));
    assert(!opdLinearPanel(false,0x42475241,3000,2120,12032));
    assert(!opdLinearPanel(true,0x26424741,3000,2120,12032));
    assert(!opdLinearPanel(true,0x42475241,3000,2030,12032));
    assert(!opdLinearPanel(true,0x42475241,2120,3000,8512));
    assert(!opdLinearPanel(true,0x42475241,3000,2120,12000));
    for(unsigned bpp : {4u,8u}) {
        const uint64_t pitch=3008*bpp, length=pitch*2120;
        assert(opdPanelAlias(3000,2120,2120,3000,3,bpp,pitch,pitch,0,length));
        assert(!opdPanelAlias(2120,3000,2120,3000,3,bpp,pitch,pitch,0,length));
        assert(!opdPanelAlias(3000,2120,3000,2120,3,bpp,pitch,pitch,0,length));
        assert(!opdPanelAlias(3000,2120,2120,3000,1,bpp,pitch,pitch,0,length));
        assert(!opdPanelAlias(3000,2120,2120,3000,3,bpp,pitch,pitch,8,length));
        assert(!opdPanelAlias(3000,2120,2120,3000,3,bpp,pitch,pitch,0,length-pitch));
        assert(!opdPanelAlias(3000,2120,2120,3000,3,bpp,pitch-64,pitch,0,length));
    }
    assert(opdPortraitCrop(0,0,2120,3000,0,0,2120,3000));
    assert(opdPortraitCrop(2119,2999,1,1,0,0,1,1));
    assert(!opdPortraitCrop(0,0,3000,2120,0,0,3000,2120));
    assert(!opdPortraitCrop(0,0,512,512,0,0,512,512));
    assert(!opdPortraitCrop(0,2119,1,2,0,2,1,3));
    assert(!opdPortraitCrop(UINT64_MAX,0,2,3000,0,0,2120,3000));
    assert(!opdPortraitCrop(0,1,1,UINT64_MAX,0,0,2120,3000));
    assert(!opdPortraitCrop(0,0,1,1,0,UINT64_MAX,2120,3000));
    puts("PASS 014 full physical views, logical crops, ambiguous boxes and overflow");
    assert(opdPollMs(true,true,true)==100 && opdPollMs(false,false,false)==16);
    assert(opdPollMs(false,true,false)==8 && opdPollMs(false,false,true)==8);
    assert(opdUiBurst(false,false,120,1,2,150,79));
    for(unsigned i=0;i<16;++i)
        assert(opdUiBurst(false,false,144,i,3,220,32)==(i==1));
    assert(!opdUiBurst(true,false,120,1,3,220,32));
    assert(!opdUiBurst(false,true,120,1,3,220,32));
    assert(!opdUiBurst(false,false,60,1,3,220,32));
    assert(!opdUiBurst(false,false,120,1,1,220,32));
    assert(!opdUiBurst(false,false,120,1,2,149,32));
    assert(!opdUiBurst(false,false,120,1,2,220,80));
    puts("PASS 014 initial UI burst, steady activity, game, sleep and low-refresh exclusions");
}
""")
    sp.run([binary],check=True)
if len(sys.argv)==2:
    out=Path(sys.argv[1]).resolve()
    build=out/"work/tree/build/native-legacy-display"
    cpu=(build/"PadCpuFreq.cpp").read_text()
    assert "opdPollMs(dispAsleep" in cpu and "opdUiBurst(dispAsleep" in cpu
    assert (build/"OpdUiCadence.h").read_bytes()==(drivers/"OpdUiCadence.h").read_bytes()
    kernel=(out/"kernel.macho").read_bytes()
    assert b"cai-ui: jobs=" in kernel and b"cai-pose: raw=" in kernel
    # Match the complete HID descriptors in the linked image. There must
    # still be exactly one 3 x signed 16-bit input after each report ID.
    for usage, report, vendor, xyz in ((0x73,4,3,0x453),(0x7a,6,9,0x457)):
        outer=bytes((5,0x20,9,usage,0xa1,1,0x85,report))
        physical=bytes((6,0,0xff,9,vendor,0xa1,0,5,0x20))
        axes=b''.join(b'\x0a'+axis.to_bytes(2,'little') for axis in range(xyz,xyz+3))
        fields=bytes.fromhex('16 0080 26 ff7f 36 0080 46 ff7f 55 0d 75 10 95 03 81 02')
        assert outer+physical+axes+fields+b'\xc0\xc0' in kernel, report
    orientation=bytes.fromhex('05 20 09 8a a1 01 85 05 06 0c ff 19 64 29 6a 15 00 25 01 75 01 95 07 81 02 '
                              '75 01 95 01 81 03 06 00 ff 09 23 a1 00 06 15 ff 09 02 15 00 26 ff 00 75 40 '
                              '95 01 81 02 c0 c0')
    assert orientation in kernel
    print("PASS 014 packed sensor collections, report IDs, XYZ order, 7-byte axes and 10-byte orientation")
    audio=(out/"hal/ShengAudio.driver/ShengAudio").read_bytes()
    assert b"opd-mic-source: selected=" in audio and b"opd-mic-source: started=1" in audio
    bundle=(out/"work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal").read_bytes()
    assert b"nm-opd-view: alias=" in bundle and b"nm-opd-sync: reason=" in bundle
    for path in (b"copyFromTexture", b"compute", b"fragment"):
        assert path + b": panel sync failed" in bundle, path
    print("PASS 014 staged cadence, kernel, audio plug-in and Metal markers")
