// Exercise the actual staged C++ allocator and C translation code together.
// The descriptor, address space, cache and SMMU registers are host models.
#include <cassert>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <initializer_list>
#include "PadIrisHfi.h"
#include "QcomIrisMmu.h"
#include "OpdIrisStartup.h"

using IOOptionBits = unsigned;
using IOByteCount = size_t;
constexpr unsigned kernel_task=0, kIODirectionInOut=3, kIOMemoryMapperNone=0x800, kIOReturnSuccess=0;
static bool restricted;
static uint64_t nextPA;
static size_t allocated, cleaned;
static unsigned stage;
static void progress(unsigned step) { stage = step; }
static void cleanToPoc(const volatile void *bytes,size_t n) {
    assert(!(reinterpret_cast<uintptr_t>(bytes) & 4095) && (n == 4096 || n == 16384));
    ++cleaned;
}
struct IOBufferMemoryDescriptor {
    alignas(16384) unsigned char bytes[16384];
    uint64_t physical;
    size_t size;
    static IOBufferMemoryDescriptor *inTaskWithOptions(int,unsigned flags,size_t n,size_t align) {
        assert(!restricted && align == 16384 && flags == (kIODirectionInOut|kIOMemoryMapperNone));
        assert((allocated == 0 && n == 16384) || (allocated > 0 && n == 4096));
        ++allocated;
        auto *md = new IOBufferMemoryDescriptor;
        memset(md->bytes,0xdd,sizeof md->bytes);
        md->physical = nextPA;
        nextPA += 16384;
        md->size = n;
        return md;
    }
    int prepare() { return 0; }
    void complete() {}
    void release() { --allocated; delete this; }
    uint64_t getPhysicalSegment(int at,size_t *n,int flags) {
        assert(!at && flags == kIOMemoryMapperNone);
        *n = size;
        return physical;
    }
    void *getBytesNoCopy() { return bytes; }
};
#define IONew(T,n) (assert(!restricted), new T[n])
#define IODelete(p,T,n) delete[] p
#include "tables.inc"
#include "registers.inc"

static uint64_t translate(TablePages &pool, uint64_t table, uint32_t va) {
    for (auto shift : {30u,21u,12u}) {
        auto page = TablePages::find(&pool,table);
        assert(page);
        uint64_t entry = page[(va>>shift)&511];
        if (!(entry&1)) return 0;
        assert((entry&3)==3);
        table = entry & 0x0000fffffffff000ull;
    }
    return table;
}
static void replay(unsigned bits,unsigned code) {
    assert(!allocated);
    memset(regs,0,sizeof regs);
    nextPA = bits == 32 ? 0x40000000ull : 0x8c0000000ull;
    uint64_t root=nextPA;
    w32(nullptr,0x20,1U<<30);
    w32(nullptr,0x24,0x60000050);
    w32(nullptr,0x28,0x1505 | (code<<4));
    TablePages pool{};
    pool.limit=1ull<<bits;
    pool.provider={&pool, TablePages::allocate, TablePages::find, TablePages::overlaps};
    const ArmSmmu4KLiveVisibility visibility={&pool,publishTable};
    struct qcom_iris_mmu m{};
    cleaned=0;
    assert(!qcom_iris_mmu_prepare(&m,&memory,&pool.provider,&visibility,bits));
#if OPD_IRIS_OWNED_VISIBILITY
    assert(stage==2642);
    auto page = pool.pages[0].mapping;
    assert(publishTable(nullptr,page,4096));
    assert(publishTable(&pool,nullptr,4096));
    assert(publishTable(&pool,page+1,4096));
    assert(publishTable(&pool,page+512,4096));
    assert(publishTable(&pool,page,16384));
#else
    assert(stage==26);
#endif
    assert(allocated==1 && pool.count==1 && cleaned==2);
    assert(!qcom_iris_mmu_reserve_boot(&m));
    assert(pool.boot.warm([&](uint64_t *pa,volatile uint64_t **va) {return pool.allocate(&pool,pa,va);}));
    assert(pool.boot.restricted && pool.count==3 && pool.boot.count==2 && allocated==1);
    restricted=true;
    assert(!qcom_iris_mmu_program(&m,&io,0,0x21,64));
    for (auto d:kDevicePages) {
        assert(!qcom_iris_mmu_map_fixed(&m,d.iova,d.physical,4096,0,2));
        assert(translate(pool,root,d.iova)==d.physical);
    }
    assert(!pool.boot.count && pool.count==3 && allocated==1 && !m.poisoned);
    assert(!TablePages::find(&pool,root+12288));
    for (unsigned i=12288;i<16384;++i) assert(!pool.owner->bytes[i]);
    restricted=pool.boot.restricted=false;
    struct qcom_iris_segment uc{0x80000000ull,3u<<20};
    uint32_t iova=0;
    assert(!qcom_iris_mmu_map(&m,&uc,1,1u<<20,&iova));
    for (unsigned i=0;i<uc.bytes;i+=4096) assert(translate(pool,root,iova+i)==uc.physical+i);
    assert(!qcom_iris_mmu_unmap(&m,iova,uc.bytes));
    assert(!translate(pool,root,iova));
    for (auto d:kDevicePages) assert(translate(pool,root,d.iova)==d.physical);
    assert(!qcom_iris_mmu_disable(&m));
    qcom_iris_mmu_free(&m);
    for (size_t i=3;i<pool.count;++i) pool.pages[i].memory->release();
    pool.owner->release();
    if (pool.pages!=pool.initial) delete[] pool.pages;
    assert(!allocated);
}
int main() {
    const unsigned bits[]={32,36,40,42,44,48};
    for (unsigned n=0;n<6;++n) replay(bits[n],n);
    puts("PASS Iris integrated model, six output widths, 16 KiB root block, 3 fixed maps and 768 data pages");
}
