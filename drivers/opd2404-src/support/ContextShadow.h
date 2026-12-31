#pragma once
#include <stdint.h>
// Read the firmware image only in DWC3's initialization window. Never write the shared SMMU.
struct ContextShadow {
    const volatile uint32_t *base;
    struct Entry { unsigned offset; uint32_t value; } entries[16]{};
    unsigned count=0;
    bool failed=false;
    explicit ContextShadow(const volatile uint32_t *p):base(p){}
    uint32_t read(unsigned off) const {
        if(failed || off>=0xd0000 || (off&3))return UINT32_MAX;
        for(unsigned i=0;i<count;++i)if(entries[i].offset==off)return entries[i].value;
        return base[off/4];
    }
    void write(unsigned off,uint32_t value){
        if(off<0x1000 || off>=0xd0000 || (off&3)){failed=true;return;}
        for(unsigned i=0;i<count;++i)if(entries[i].offset==off){entries[i].value=value;return;}
        if(count==16){failed=true;return;}
        entries[count++]={off,value};
    }
    void barrier(){}
    void pause(){}
};
