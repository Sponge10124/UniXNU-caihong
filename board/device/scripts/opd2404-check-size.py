#!/usr/bin/env python3
"""Parse both actual OPD2404 HID profiles and replay Darwin 24 axis calibration."""
from pathlib import Path
from tempfile import TemporaryDirectory
import os
import subprocess as sp

here=Path(__file__).resolve().parent
root=here.parents[2]
family=root/'build/refer/darwin24/IOHIDFamily'
hid=family/'IOHIDFamily'
parser=family/'IOHIDSystem/IOHIDDescriptorParser'
source=(root/'drivers/opd2404-src/NativeHidInput.cpp').read_text()
def piece(text,start,end):
    i=text.index(start)
    return text[i:text.index(end,i)]

def profile(src):
    return ('#include <cstdio>\n#include <cstring>\n#include <cassert>\n'
            +piece(src,'#define FINGER_DESC','#define TOUCH_FINGERS')
            +piece(src,'static const unsigned char accelDescriptor','static uint64_t caiSamples')
            +piece(src,'static const unsigned char caiButtonsDescriptor','class NativeHidInput')
            +r"""
int main(){
    unsigned char p[4096];
    size_t n=caiHidProfile(0,false,true,p,sizeof(p));
    assert(n==sizeof(touchDescriptor)+sizeof(caiButtonsDescriptor));
    assert(fwrite(p,1,n,stdout)==n);
}
""")

# Compile the Darwin 24 calculations themselves. Only getters, storage and
# constructors are replaced by PODs wired to the real parsed capabilities.
driver=(hid/'IOHIDEventDriver.cpp').read_text()
element=(hid/'IOHIDElementPrivate.cpp').read_text()
util=(hid/'IOHIDFamilyPrivate.cpp').read_text()
for coord in 'XY':
    if coord+' = element->getScaledFixedValue(kIOHIDValueScaleTypeCalibrated);' not in driver:
        raise SystemExit("Unexpected coordinate scale")
cpp=r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include "IOHIDDescriptorParser.h"
using IOHIDValueScaleType=int;
enum { kIOHIDValueScaleTypeCalibrated=1,kIOHIDValueScaleTypeExponent=2 };
struct IOHIDElementPrivate {
    HIDValueCapabilities cap{};
    int value=0;
    int _unitExponent=0;
    struct Calibration { int min,max,satMin,satMax,dzMin,dzMax; } storage{}, *_calibration=&storage;
    int getLogicalMin(){return cap.logicalMin;}
    int getLogicalMax(){return cap.logicalMax;}
    int getPhysicalMin(){return cap.physicalMin;}
    int getPhysicalMax(){return cap.physicalMax;}
    int getValue(){return value;}
    void setCalibration(int a,int b,int c,int d){storage={a,b,c,d,0,0};}
    IOFixed getScaledFixedValue(IOHIDValueScaleType);
};
using IOHIDElement=IOHIDElementPrivate;
struct IOHIDEventDriver {
    static void calibrateJustifiedPreferredStateElement(IOHIDElement *, SInt32);
};
''' +piece(util,'IOFixed getFixedValue(uint32_t','//---------------------------------------------------------------------------')+piece(driver,'void IOHIDEventDriver::calibrateJustifiedPreferredStateElement','//===')+piece(element,'IOFixed IOHIDElementPrivate::getScaledFixedValue(IOHIDValueScaleType type)\n','UInt32 IOHIDElementPrivate::getValue(IOOptionBits')+r'''
struct Profile {
    HIDValueCapabilities val[128]{};
    HIDButtonCapabilities button[128]{};
    UInt32 nv=128,nb=128;
    HIDPreparsedDataRef data=nullptr;
    unsigned char d[4096]{};
    explicit Profile(const char *name) {
        FILE *fp=fopen(name,"rb"); assert(fp);
        size_t length=fread(d,1,sizeof(d),fp);
        assert(length && length<sizeof(d)); fclose(fp);
        assert(!HIDOpenReportDescriptor(d,length,&data,0));
        IOByteCount n=0;
        assert(!HIDGetReportLength(kHIDInputReport,3,&n,data) && n==62);
        assert(!HIDGetReportLength(kHIDInputReport,2,&n,data) && n==2);
        assert(!HIDGetValueCapabilities(kHIDInputReport,val,&nv,data));
        assert(!HIDGetButtonCapabilities(kHIDInputReport,button,&nb,data));
    }
    ~Profile(){assert(!HIDCloseReportDescriptor(data));}
};
int main(int argc,char **argv) {
    assert(argc==3);
    Profile a(argv[1]),b(argv[2]);
    assert(a.nv==b.nv && a.nb==b.nb);
    assert(!memcmp(a.button,b.button,a.nb*sizeof(a.button[0])));
    unsigned n[2]={},checks=0;
    for(unsigned i=0;i<a.nv;i++){
        auto before=a.val[i],after=b.val[i];
        if(before.reportID==3 && before.usagePage==1){
            unsigned axis=before.u.notRange.usage-0x30;
            assert(axis<2 && before.collectionUsage==0x22 && before.collectionUsagePage==13);
            assert(before.isAbsolute && before.logicalMin==0 && before.logicalMax==32767);
            assert(after.physicalMin==0 && after.physicalMax==(axis?2500:1770));
            assert(after.units==0x11 && (after.unitExponent&15)==14);
            auto mm=[](const HIDValueCapabilities &c){
                return getFixedValue(c.physicalMax-c.physicalMin,c.units,c.unitExponent);
            };
            assert(mm(before)==32767 && mm(after)==(axis?250:177)*65536);
            IOHIDElement x{},y{};
            x.cap=before; y.cap=after;
            x._unitExponent=before.unitExponent; y._unitExponent=after.unitExponent;
            for(int removal : {0,2}) {
                IOHIDEventDriver::calibrateJustifiedPreferredStateElement(&x,removal);
                IOHIDEventDriver::calibrateJustifiedPreferredStateElement(&y,removal);
                for(int value=0;value<=32767;value++){
                    x.value=y.value=value;
                    IOFixed p=x.getScaledFixedValue(kIOHIDValueScaleTypeCalibrated);
                    IOFixed q=y.getScaledFixedValue(kIOHIDValueScaleTypeCalibrated);
                    assert(p==q && p>=0 && p<=65536);
                    if(!removal) assert(p==(int64_t(value)*65536/32767));
                    ++checks;
                }
            }
            after.physicalMax=before.physicalMax;
            after.units=before.units;
            after.unitExponent=before.unitExponent;
            ++n[axis];
        }
        assert(!memcmp(&before,&after,sizeof(before)));
    }
    assert(n[0]==10 && n[1]==10);
    printf("PASS Darwin 24 parser: 10 absolute XY pairs, 62B touch, 2B consumer, all other capabilities unchanged\n");
    printf("PASS SurfaceDimensions: 32767/32767 -> 11599872/16384000 (177/250 mm, 16.16)\n");
    printf("PASS %u calibrated samples identical across all 32768 values, 20 axes and 0/2%% removal\n",checks);
}
'''
with TemporaryDirectory() as tmp:
    t=Path(tmp)
    env=dict(os.environ,TMPDIR=str(t))
    def run(*cmd,**kw):
        return sp.run(['xcrun',*cmd],check=True,cwd=t,env=env,**kw)
    def build(src,macro):
        flags=['-DCAIHONG_HID_22G100=1'] if macro else []
        run('clang++','-std=c++17','-Wall','-Werror',*flags,'-x','c++','-','-o','profile',input=profile(src),text=True)
        return sp.check_output([t/'profile'])
    original=build(source,False)
    updated=build(source,True)
    assert updated!=original and original[632:]==updated[752:]
    print('PASS 22G100 consumer descriptor identical to the legacy profile', flush=True)
    (t/'before.bin').write_bytes(original)
    (t/'after.bin').write_bytes(updated)
    flags=['-Wno-multichar','-Wno-deprecated-declarations','-I'+str(family/'IOHIDSystem/IOKit/hidsystem'),'-I'+str(hid),'-O1','-fsanitize=address']
    run('clang','-std=gnu11',*flags,'-c',*sorted(parser.glob('*.c')))
    run('clang++','-std=c++17',*flags,'-include','initializer_list','-fsanitize=undefined','-fno-sanitize-recover=all',*sorted(t.glob('*.o')),'-x','c++','-','-o',t/'verify',input=cpp,text=True)
    sp.run([t/'verify',t/'before.bin',t/'after.bin'],check=True,env=env)
