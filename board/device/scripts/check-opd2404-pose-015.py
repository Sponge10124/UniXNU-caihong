#!/usr/bin/env python3
"""Exercise the read-only 015 motion registry status for all four HID devices."""
from pathlib import Path
import subprocess as sp
import tempfile

drivers = Path(__file__).resolve().parents[3]/"drivers/opd2404-src"
with tempfile.TemporaryDirectory() as temp:
    test = Path(temp)/"motion"
    sp.run(["xcrun","--sdk","macosx","clang++","-std=c++17","-Wall","-Wextra","-Werror",
            "-fsanitize=address,undefined","-fno-sanitize-recover=all","-I",drivers,"-x","c++","-","-o",test],
            text=True,check=True,input=r"""
#include <cassert>
#include <cstring>
#include "OpdMotionStatus015.h"
struct Driver {
    const char *kind;
    unsigned mask;
    const void *getProperty(const char *name) const {
        const char *keys[] = {kind,"DeviceUsagePairs","Built-In","Transport",
                              "ReportInterval","LocationID","SensorProperties"};
        for(unsigned i=0;i<7;i++) if(!strcmp(name,keys[i]))return mask&(2u<<i)?this:nullptr;
        return nullptr;
    }
};
int main() {
    const char *kind[]={"Accel","DeviceOrientation","Gyro","Compass"};
    for(unsigned j=0;j<4;j++) {
        Driver d={kind[j],0};
        assert(!opdMotionStatus015<Driver>(nullptr,j+1));
        assert(!opdMotionStatus015(&d,0));
        assert(!opdMotionStatus015(&d,5));
        for(unsigned mask=0;mask<256;mask+=2) {
            d.mask=mask;
            assert(opdMotionStatus015(&d,j+1)==(mask|1));
            assert(opdMotionStatus015(&d,1+(j+1)%4)==((mask|1)&~2u));
        }
    }
}
""")
    sp.run([test],check=True)
print("PASS 015 motion registry status, four sensors, 512 presence masks and missing drivers")
