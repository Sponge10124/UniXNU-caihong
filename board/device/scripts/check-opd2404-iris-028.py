#!/usr/bin/env python3
"""Replay the Iris transport's request paths with failing queue and send mappings."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

if not __debug__ or len(sys.argv) > 2:
    raise SystemExit("Expected assertions and optional staged build directory")
path = Path(__file__).resolve().parents[1] / "drivers/QcomIris/kernel/VtParavirt.cpp"
if len(sys.argv) == 2:
    stage = Path(sys.argv[1]) / "work/tree/build/native-legacy-display/iris33"
    path = stage / "kernel/VtParavirt.cpp"
    assert b"cai-iris-transport28:" in (stage / "VtParavirt.o").read_bytes()
src = path.read_text()
methods = (src[src.index("static void vtTransportFailure028"):src.index("// Selector 3:")] +
           src[src.index("IOReturn AppleVideoToolboxParavirtualizationUserClient::externalMethod"):
               src.index("#if !VT_NATIVE_KEXT", src.index("::registerNotificationPort("))])
host = r"""
#include <cassert>
#include <cstdint>
using IOReturn=int; using UInt32=unsigned;
using mach_port_t=int; using io_user_reference_t=int;
struct IOExternalMethodDispatch {}; struct OSObject {};
struct IOExternalMethodArguments {
    unsigned scalarInputCount=1, scalarOutputCount=3, structureInputSize=0;
    uint64_t scalarInput[1]={}, scalarOutput[3]={};
};
constexpr int kIOReturnNoMemory=1, kIOReturnSuccess=0, kIOReturnBadArgument=2, kIOReturnUnsupported=3;
constexpr int kIOMapAnywhere=0,kIODirectionInOut=0,kIOMemoryKernelUserShared=0,kernel_task=0,page_size=16384;
using IOOptionBits = unsigned;
constexpr unsigned FirstSendBytes=16384, MaxSendBytes=64u<<20, QueueBytes=2u<<20, MaxSurfaces=5;
uint32_t vt_paravirt_buffer_fail, vt_paravirt_selectors[8], vt_paravirt_notify_calls,
         vt_paravirt_notify_type, vt_paravirt_notify_result, vt_paravirt_uuids;
static unsigned failAt, live, notices, locked, logs[7];
void IOLockLock(unsigned x) { assert(!(locked&x)); locked|=x; }
void IOLockUnlock(unsigned x) { assert(locked&x); locked&=~x; }
void IOLockWakeup(unsigned,void*,bool){}
void IOLog(const char *,unsigned stage,unsigned rc){
    assert(!locked && rc && stage>=1 && stage<=6); ++logs[stage];
}
struct Obj { Obj(){++live;} ~Obj(){--live;} };
#define OSSafeReleaseNULL(p) do { delete (p); (p)=nullptr; } while (0)
struct IOMemoryMap:Obj { uint64_t getAddress() { return 1; } };
struct IOMemoryDescriptor:Obj {
    unsigned step=2;
    IOMemoryMap *createMappingInTask(int,int,int) {return failAt==step ? nullptr : new IOMemoryMap;}
};
struct IOSharedDataQueue:Obj {
    static IOSharedDataQueue *withCapacity(unsigned) {return failAt==1 ? nullptr : new IOSharedDataQueue;}
    IOMemoryDescriptor *getMemoryDescriptor(){return new IOMemoryDescriptor;}
    void setNotificationPort(int) {++notices;}
};
struct IOBufferMemoryDescriptor:IOMemoryDescriptor {
    static IOBufferMemoryDescriptor *inTaskWithOptions(int,unsigned,uint64_t,int) {
        if (failAt==3) return nullptr;
        auto *buf=new IOBufferMemoryDescriptor; buf->step=4; return buf;
    }
};
struct AppleVideoToolboxParavirtualizationUserClient {
    unsigned lock=1, sendLock=2, owner=0; uint64_t capacity=0;
    IOSharedDataQueue *queue=nullptr; IOBufferMemoryDescriptor *send=nullptr;
    IOMemoryMap *queueMap=nullptr, *sendMap=nullptr;
    ~AppleVideoToolboxParavirtualizationUserClient(){delete sendMap; delete send; delete queueMap; delete queue;}
    IOReturn buffers(uint64_t,uint64_t*,uint32_t&);
    IOReturn message(uint64_t,const uint64_t*,unsigned,uint64_t*) {return kIOReturnBadArgument;}
    IOReturn externalMethod(uint32_t,IOExternalMethodArguments*,IOExternalMethodDispatch* =nullptr,
                            OSObject* =nullptr,void* =nullptr);
    IOReturn registerNotificationPort(mach_port_t,UInt32,io_user_reference_t);
};
"""
cases = r"""
int main(){
    for(unsigned i=1;i<=4;++i){
        AppleVideoToolboxParavirtualizationUserClient c;
        IOExternalMethodArguments a;
        failAt=i; notices=0;
        assert(c.registerNotificationPort(1,0,0)==kIOReturnNoMemory);
        assert(!notices && !locked && !c.send && !c.sendMap);
        assert((c.queue!=nullptr)==(c.queueMap!=nullptr));
        if(i<=2) assert(!c.queue && !live);
        assert(c.externalMethod(0,&a)==kIOReturnNoMemory);
        assert(vt_paravirt_buffer_fail==i && !locked && logs[i]==1);
        failAt=0;
        assert(!c.registerNotificationPort(1,0,0) && notices==1);
        assert(!c.externalMethod(0,&a) && a.scalarOutput[0]==FirstSendBytes && live==4);
        auto *before=c.send; failAt=4; a.scalarInput[0]=FirstSendBytes+1;
        assert(c.externalMethod(0,&a)==kIOReturnNoMemory && c.send==before && live==4);
        failAt=0;
        assert(!c.externalMethod(0,&a) && a.scalarOutput[0]==2*FirstSendBytes && live==4);
        a.scalarInput[0]=UINT64_MAX;
        assert(c.externalMethod(0,&a)==kIOReturnNoMemory && c.capacity==2*FirstSendBytes);
        assert(c.externalMethod(3,&a)==kIOReturnBadArgument && !locked);
    }
    for(unsigned i=1;i<=6;++i) assert(logs[i]==1);
    assert(!live && !locked);
}
"""
with tempfile.TemporaryDirectory(prefix="iris-028-") as tmp:
    exe = Path(tmp) / "replay"
    sp.run(["xcrun", "--sdk", "macosx", "clang++", "-std=c++17", "-O1",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            "-x", "c++", "-", "-o", exe], input=host+methods+cases, text=True, check=True)
    sp.run([exe], check=True)
print("PASS 028 Iris queue and send allocation/map retries, preserved capacity, bounded post-unlock error logs")
