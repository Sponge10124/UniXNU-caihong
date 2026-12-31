// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
namespace {
static vm_offset_t gcc_10000,gcc_52000,gcc_6b000,tcsr_clkref,parf,phy,dbi,atu;
static uint32_t rd(vm_offset_t a){return *reinterpret_cast<volatile uint32_t *>(a);}
static void wr(vm_offset_t a,uint32_t v){
    *reinterpret_cast<volatile uint32_t *>(a)=v;
    __asm__ volatile("dsb sy" ::: "memory");
}
static void wait_ms(unsigned n){IOSleep(n);}
static void wait_us(unsigned n){IODelay(n);}
static bool wait_for(vm_offset_t a,unsigned mask,unsigned expected,unsigned us,uint32_t *last){
    for(unsigned i=0;i<us;i+=5){
        unsigned value=rd(a);
        if(last)*last=value;
        if((value&mask)==expected)return true;
        IODelay(5);
    }
    return false;
}
#define say(fmt,...) IOLog("cai-wlan-worker: " fmt, ##__VA_ARGS__)
#define announce(x) say("%s\n",x)
#include "WaffleRead.inc"
#include "WaffleLink.inc"
struct Region {
    IOMemoryMap *map;
    vm_offset_t base;
    Region(uint64_t addr,unsigned bytes=4096){
        auto mem=IODeviceMemory::withRange(addr,bytes);
        map=mem?mem->map(kIOMapAnywhere|kIOMapInhibitCache):nullptr;
        if(mem)mem->release();
        base=map&&map->getLength()>=bytes?map->getVirtualAddress():0;
    }
    ~Region(){if(map)map->release();}
};
}
#include <kern/thread.h>
#include "CaihongHandoff.inc"
#include "CaihongMhi.inc"
// Enumeration only. PERST and WLAN_EN return low before releasing the two supplies.
extern "C" bool cai_pcie_enumerate(volatile uint32_t *pins,volatile uint32_t *link){
    Region g1(GCC_PHYS+0x10000),g2(GCC_PHYS+0x52000),g3(GCC_PHYS+0x6b000,8192),
        ref(TCSR_CLKREF_PHYS&~4095ul),p(PARF_PHYS,PARF_SIZE),q(PHY_PHYS,PHY_SIZE),
        d(DBI_PHYS,8192),cfg(CONF_PHYS);
    if(!g1.base||!g2.base||!g3.base||!ref.base||!p.base||!q.base||!d.base||!cfg.base)return false;
    gcc_10000=g1.base;gcc_52000=g2.base;gcc_6b000=g3.base;tcsr_clkref=ref.base+(TCSR_CLKREF_PHYS&4095);
    parf=p.base;phy=q.base;dbi=d.base;atu=dbi+4096;
    pin_page[0]=reinterpret_cast<vm_offset_t>(pins);
    for(unsigned i=1;i<4;++i)pin_page[i]=reinterpret_cast<vm_offset_t>(link+1024*(i-1));
    if(pins[0]!=0x201 || link[0]!=0x201 || (pins[1]&3) || (link[1]&3) ||
       (pins[1025]&3) || (pins[3073]&3) || link[1024]!=3 || link[2048]!=1 ||
       (rd(gccr(GCC_COLLAPSE_VOTE))&9)!=9 || (rd(gccr(GCC_VOTE_2))&0x3f) ||
       rd(tcsr_clkref) || rd(gccr(GCC_PCIE_0_BCR)) || rd(gccr(GCC_PCIE_0_PHY_BCR))) {
        say("PCIe ownership refused\n");return false;
    }
    wait_ms(60);
    pin_set(PIN_WLAN_EN,CFG_DRIVE_MA(16)|CFG_PULL_UP|CFG_OUTPUT,1);
    wait_ms(80);
    say("WLAN_EN=%x SW=%x WLAN_SW=%x\n",pins[1],pins[2049],pins[3073]);
    bool ok=false;
    if((pins[1]&3)==3 && (pins[3073]&1) && pcie_power_on() && gcc_show()){
        if(pcie_link_up() && (rd(dbi+DBI_PORT_DEBUG1)&0x20000010)==16){
            unsigned id=wlanEndpoint(cfg.base),cmd=id==0x110717cb ? rd(cfg.base+4)&0xffff : 0xffff;
            say("endpoint id=%x command=%x\n",id,cmd);
            ok=id==0x110717cb && !(cmd&7);
            if(ok)say("MHI boot ready=%u\n",readBootState(cfg.base));
            if(cai_radio_owned())return true;
            wr(atu+ATU_CTRL2,0);
        }
        wr(parf+PARF_LTSSM,rd(parf+PARF_LTSSM)&~LTSSM_EN);
        pin_set(PIN_PERST,0x201,0);
        wait_ms(2);
        wr(pin_cfg(PIN_CLKREQ),3);wr(pin_cfg(PIN_WAKE),1);
    }
    pin_set(PIN_WLAN_EN,0x201,0);
    wait_ms(50);
    say("PCIe done=%u EN=%x PERST=%x SW=%x\n",ok,pins[1],link[1],pins[3073]);
    return ok;
}
