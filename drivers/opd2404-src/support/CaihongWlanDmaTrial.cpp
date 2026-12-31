// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOLib.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include "CaihongWlanDmaPlan.h"

using namespace CaihongWlanDma;
extern "C" bool cai_wlan_early_profile(Profile *);
extern "C" int cai_wlan_prepare_inactive_dma(const Profile *,void **);
extern "C" void cai_wlan_release_inactive_dma(void **);
extern "C" volatile int32_t native_adsp_stats[16], native_battery_stats[16];
namespace {
struct Result {unsigned admission, freed; int status, adsp, error, batt;};
Result stored{};
unsigned ready;
bool healthy(){return native_adsp_stats[0]==13 && native_adsp_stats[1]==0 && native_battery_stats[0]==4;}
void report(unsigned pulse) {
    if(!__atomic_load_n(&ready,__ATOMIC_ACQUIRE))return;
    const auto &r=stored;
    IOLog("cai-wlan-dma: admitted=%u stage1=%d leaves=%u released=%u adsp=%d/%d batt=%d mmio=0 attached=0 latePulse=%u\n",
        r.admission,r.status,r.status==ArmSmmu4KSuccess ? unsigned(mapPages):0u,
        r.freed,r.adsp,r.error,r.batt,pulse);
}
void complete(unsigned admitted,int st,unsigned freed) {
    stored={admitted,freed,st,native_adsp_stats[0],native_adsp_stats[1],native_battery_stats[0]};
    __atomic_store_n(&ready,1u,__ATOMIC_RELEASE);
    report(0);
}
void allocateTrial(void *,wait_result_t) {
    Profile f{};
    if(!healthy()||!cai_wlan_early_profile(&f)||!profile(f)){
        complete(0,ArmSmmu4KStateMismatch,0);
    }else{
        void *staged=nullptr;
        const auto result=cai_wlan_prepare_inactive_dma(&f,&staged);
        const bool allocated=staged!=nullptr;
        if(staged)cai_wlan_release_inactive_dma(&staged);
        complete(1,result,allocated&&!staged);
    }
    thread_terminate(current_thread());
}
}
// Called only from the existing single GPU health worker. No test allocation
// on this worker. One separate thread, one allocation, no wait/retry, no MMIO.
extern "C" void cai_wlan_dma_trial_pulse(void){
    static unsigned enabled,pulse;
    if(!enabled){
        unsigned arg=0;
        enabled=PE_parse_boot_argn("cai-wlan-dma",&arg,sizeof arg) && arg==1 ? 1u:2u;
    }
    if(enabled!=1||pulse>=56)return;
    ++pulse;
    if(pulse==18){
        thread_t t=nullptr;
        if(kernel_thread_start(allocateTrial,nullptr,&t)==KERN_SUCCESS)thread_deallocate(t);
        else complete(0,ArmSmmu4KCapacity,0);
    } else if(pulse==26||pulse==38||pulse==54)report(pulse);
}
