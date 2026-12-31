extern "C" {
#include "CaihongPcieWlanLayout.h"
}
static bool readBootState(vm_offset_t config){
    CaiPcieIdleReadback r{};
    r.chip_id=rd(config);r.endpoint_cmd_status=rd(config+4);r.root_cmd_status=rd(dbi+4);
    r.stream_table_entry=rd(parf+0x2000+4*0x15);r.stream_route=rd(parf+0x2c00);
    r.atu_memory_ctl2=rd(atu+0x204);
    unsigned used=0,unreadable=0;
    for(unsigned i=0;i<256;++i){
        unsigned word=rd(parf+0x2000+4*i);
        used+=word!=0;unreadable+=word==UINT32_MAX;
    }
    say("BDF table nonzero=%u unreadable=%u\n",used,unreadable);
    r.endpoint_bar_before=rd(config+0x10);
    say("route=%x slot=%x mem=%x BAR=%x\n",r.stream_route,r.stream_table_entry,r.atu_memory_ctl2,r.endpoint_bar_before);
    if(r.chip_id!=0x110717cb || ((r.endpoint_cmd_status|r.root_cmd_status)&7) ||
       (r.endpoint_bar_before&~8u)!=4 || rd(config+0x14))return false;
    wr(config+0x10,UINT32_MAX);wr(config+0x14,UINT32_MAX);
    r.bar_mask_lo=rd(config+0x10);r.bar_mask_hi=rd(config+0x14);
    wr(config+0x14,0);wr(config+0x10,r.endpoint_bar_before);
    CaiPcieWlanLayout layout{};
    int err=cai_pcie0_mmio_only(&r,&layout);
    say("layout=%d mask=%x/%x address=%x size=%x\n",err,r.bar_mask_lo,r.bar_mask_hi,layout.endpoint_bar_lo,layout.endpoint_bar_size);
    if(err || layout.sid_controller || layout.sid_entry || rd(parf+0x2c00)!=1 || rd(config+0x10)!=r.endpoint_bar_before || rd(config+0x14))return false;
    Region bar(layout.endpoint_bar_lo&~15u,0x100000);
    if(!bar.base)return false;
    unsigned bridge=rd(dbi+0x20);
    if(!atu_region(1,ATU_TYPE_MEM,layout.mem_base,layout.mem_limit-layout.mem_base+1,layout.mem_base)){
        wr(atu+0x204,0);return false;
    }
    wr(dbi+0x20,layout.bridge_mem_window);
    wr(config+0x10,layout.endpoint_bar_lo);
    bool ok=false;
    if(rd(config+0x10)==layout.endpoint_bar_lo && rd(dbi+0x20)==layout.bridge_mem_window){
        wr(dbi+4,(r.root_cmd_status&0xffff)|2);
        wr(config+4,(r.endpoint_cmd_status&0xffff)|2);
        if((rd(config+4)&7)==2 && (rd(dbi+4)&7)==2 && (rd(dbi+DBI_PORT_DEBUG1)&0x20000010)==16){
            unsigned n=rd(bar.base),v=rd(bar.base+8),bhi=rd(bar.base+0x28),status=rd(bar.base+0x48);
            say("MHI len=%x ver=%x bhi=%x status=%x\n",n,v,bhi,status);
            // Boot ROM may expose BHI before MHIVER is initialized.
            for(unsigned i=0;i<100;++i){
                bhi=rd(bar.base+0x28);
                if(!bhi || (bhi&3) || bhi>0x1ff80){wait_ms(5);continue;}
                unsigned ee=rd(bar.base+bhi+0x28);
                if(ee>=8){wait_ms(5);continue;}
                say("BHI ee=%x master=0\n",ee);
                ok=ee==0 && !(rd(bar.base+0x48)&4);
                if(ok) {
                    auto w=bar.base+0x310c;
                    unsigned prev=rd(w);
                    if(prev!=UINT32_MAX){
                        wr(w,0x40000036);
                        unsigned hw=rd(w)==0x40000036 ? rd(bar.base+0x80000):0;
                        say("Kiwi HW=%x\n",hw);
                        wr(w,prev);
                        ok=rd(w)==prev;
                        if(ok && hw==0x40170200 && bhi==0x100 && n==0x100 && !status && !unreadable && takeRadio(config))return true;
                    }
                }
                break;
            }
        }
        wr(config+4,r.endpoint_cmd_status&0xffff);wr(dbi+4,r.root_cmd_status&0xffff);
    }
    wr(config+0x10,r.endpoint_bar_before);wr(dbi+0x20,bridge);wr(atu+0x204,0);
    return ok && !(rd(atu+0x204)&ATU_ENABLE) && !(rd(config+4)&7) && !(rd(dbi+4)&7);
}
