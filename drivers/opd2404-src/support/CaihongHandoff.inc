#include "CaihongRoute.h"
extern "C" bool cai_wlan_isolated();
extern "C" void opd2404_wifi_start();
static unsigned handoff;
extern "C" bool cai_radio_owned(){return __atomic_load_n(&handoff,__ATOMIC_ACQUIRE)!=0;}
struct RadioPort {
    vm_offset_t config;
    bool idle() const {
        return rd(config)==0x110717cb && (rd(config+4)&7)==2 && (rd(dbi+4)&7)==2 &&
            rd(config+0x10)==0x60400004 && !rd(config+0x14) && (rd(atu+0x204)&ATU_ENABLE) &&
            (rd(dbi+DBI_PORT_DEBUG1)&0x20000010)==16;
    }
    bool isolated() const {return cai_wlan_isolated();}
    uint32_t read(unsigned i) const {return rd(parf+0x2000+4*i);}
    void write(unsigned i,unsigned v){wr(parf+0x2000+4*i,v);}
    unsigned route() const {return rd(parf+0x2c00);}
    void route(unsigned v){wr(parf+0x2c00,v);}
};
static void radioThread(void *,wait_result_t){
    opd2404_wifi_start();
    thread_terminate(current_thread());
}
static bool takeRadio(vm_offset_t config){
    RadioPort port{config};
    if(cai_radio_owned() || !CaiRoute::install(port))return false;
    unsigned cmd=rd(dbi+4)&0xffff;
    wr(dbi+4,cmd|4);
    if((rd(dbi+4)&7)==6 && (rd(config+4)&7)==2 && !port.route() && port.read(21)==0x01000100 &&
       port.isolated()){
        thread_t t=nullptr;
        if(kernel_thread_start(radioThread,nullptr,&t)==KERN_SUCCESS){
            __atomic_store_n(&handoff,1u,__ATOMIC_RELEASE);
            thread_deallocate(t);
            say("handoff SID=1401 root=6 endpoint driver started\n");
            return true;
        }
    }
    wr(dbi+4,cmd);
    return false;
}
