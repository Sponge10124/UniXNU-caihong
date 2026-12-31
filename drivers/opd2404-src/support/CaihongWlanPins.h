#pragma once
#include <stdint.h>
namespace CaiPins {
struct Pin {
    volatile uint32_t *reg;
    uint32_t ctl,io;
    bool changed;
    bool sample(volatile uint32_t *p) {
        reg=p;
        ctl=p?p[0]:UINT32_MAX;
        io=p?p[1]:UINT32_MAX;
        return p && ctl!=UINT32_MAX && io!=UINT32_MAX && !(ctl&0x3c) && !(io&3);
    }
    bool low() const {
        return reg && (reg[0]&0x23c)==0x200 && !(reg[1]&3);
    }
    // Stock GPIO mode, 2 mA, pull down. Only enable an already-low latch.
    uint32_t target() const {return (ctl&~0x3ffu)|0x201;}
    bool hold() {
        if(!reg || reg[0]!=ctl || reg[1]!=io || (ctl&0x3c) || (io&3))return false;
        if(ctl&0x200)return low();
        changed=true;
        reg[0]=target();
        __sync_synchronize();
        return reg[0]==target() && low();
    }
    bool restore() {
        if(!changed)return true;
        if(reg[0]!=target())return reg[0]==ctl;
        reg[0]=ctl;
        __sync_synchronize();
        return reg[0]==ctl;
    }
};
}
