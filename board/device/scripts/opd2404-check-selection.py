#!/usr/bin/env python3
"""Replay touch group boundaries and controller-ID reordering on the host."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
code = r"""
#include "TouchSelection.h"
#include <cstdio>
#include <cassert>
int main() {
    for (unsigned single=0; single<2; ++single) {
        volatile uint32_t stats[8] = {single};
        TouchSelection sel;
        nvt_contact points[10]{};
        auto sample = [&](unsigned n, int id) {
            const nvt_contact *p=points;
            const unsigned selected = sel.select(p,n,stats);
            if (!single) {
                assert(n==selected && p==points);
            } else if (id) {
                assert(selected==1 && p>=points && p<points+n && p->tracking_id==id);
            } else assert(!selected);
        };
        for (int i=0; i<10; ++i) points[i].tracking_id=i+1;
        sample(0,0);
        sample(1,1);
        sample(2,1);
        points[1].tracking_id=1;
        points[0].tracking_id=2;
        points[1].y=1000;
        sample(2,1);  // order changes, same active ID
        sample(1,0);  // lift owner while peer remains
        sample(2,0);  // no implicit transfer or re-entry until all lift
        sample(0,0);
        sample(2,2);  // simultaneous down
        sample(10,2);
        sel.reset();  // controller/PM reset
        points[0].tracking_id=10;
        sample(1,10);
        sample(0,0);
        assert(stats[TouchSelection::Groups]==3 && stats[TouchSelection::MultiStart]==1);
        assert(stats[TouchSelection::MultiGroups]==2 && stats[TouchSelection::MultiFrames]==5);
        assert(stats[TouchSelection::Peak]==10 && stats[TouchSelection::Near]==2);
        assert(stats[TouchSelection::Lost]==single);
        for(int id=1;id<=10;++id) {
            points[0].tracking_id=id;
            for(int tick=0; tick<240; ++tick) {
                points[0].x=15000;
                points[0].y=20319-70*tick;
                sample(1,id);
            }
            sample(0,0);
        }
    }
    puts("PASS: single mode follows first ID, no handoff, all ten IDs, PM reset, normal mode preserves all points");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/"select"
    subprocess.run(["xcrun","clang++","-std=c++17","-Wall","-Wextra","-Werror",
                    "-fsanitize=address,undefined","-fno-sanitize-recover=all","-x","c++",
                    "-I",root/"drivers/opd2404-src","-I",root/"board/device/package",
                    "-", "-o",exe], input=code, text=True, check=True)
    subprocess.run([exe], check=True)
