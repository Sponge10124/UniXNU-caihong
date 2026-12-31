// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/thread.h>
#include <mach/mach_time.h>

extern "C" {
uint64_t sheng_cpu_idle_mach(int);
extern uint32_t processor_avail_count;
extern volatile uint32_t armcpu_cpu_init_completed, sheng_idle_disallowed[8], native_hid_input_events[8];
extern volatile uint64_t armcpu_ipi_sent;
extern uint32_t opd2404_direct_latches;
extern volatile int32_t native_battery_stats[16];
void cai_scan_threads(void *);
void cai_widget_setup(void);
void cai_overlay_tick(void);
void cai_overlay_refresh(void);
unsigned cai_scan_size(void);
void cai_cpu_log(const char *line) { IOLog("cai-cpu: %s\n",line); }
}
#include <pexpert/pexpert.h>
#include "CaihongPolicy.h"
#include "Scroll.h"
#include "UiDeadline.h"
#include "Stroke.h"
extern "C" void opd2404_cpufreq_start(void);
extern "C" void opd2404_thermal_start(void);
extern "C" unsigned cai_v471_warm;
extern "C" volatile int32_t opd2404_thermal_now[6];
extern "C" bool opd2404_gop_asleep(void);

namespace {
struct Domain {
    IOMemoryMap *map;
    volatile const uint32_t *regs;
    unsigned vote, top, maxL, reason, row;
};
// OPD2404 v1 read-only EPSS capture, CPU7 has four additional single-core
// rows. Match all 40 words including duplicate padding. The active index
// cannot name padding. The single-core suffix is never accepted on d0/1/3.
static unsigned caiCheckDomain(Domain &d, unsigned id) {
    d.row=40;
    d.top=d.maxL=0;
    d.vote=UINT32_MAX;
    if (!d.map) {
        auto *mem=IODeviceMemory::withRange(0x17d91000ULL+id*4096,4096);
        if (!mem) return 1;
        d.map=mem->map(kIOMapAnywhere | kIOMapInhibitCache);
        mem->release();
    }
    if (!d.map) return 2;
    auto r=d.regs=reinterpret_cast<volatile const uint32_t *>(d.map->getVirtualAddress());
    if (!r) return 3;
    if (!(r[0]&1u)) return 4;
    if (r[0xb0/4]!=0x9b30u) return 5;
    const auto &p=policies[id];
    constexpr unsigned prime[4]={162,166,169,172};
    const unsigned base=id ? 0x40030000u : 0x40020000u;
    const bool suffix=id==2 && r[0x100/4+p.top+1]==(0x40010000u|prime[0]);
    d.top=p.top+(suffix?4u:0u);
    for (unsigned row=0;row<40;++row) {
        const unsigned n=row<d.top?row:d.top;
        const unsigned expect=n<=p.top ? (base|p.lut[n]) : (0x40010000u|prime[n-p.top-1]);
        if (r[0x100/4+row]!=expect) { d.row=row; return 6; }
    }
    d.maxL=suffix ? prime[3] : p.lut[p.top];
    d.vote=r[0x320/4];
    return d.vote<=d.top ? 0u : 7u;
}
static unsigned caiQualifyAll(Domain (&domains)[4],unsigned &tries) {
    unsigned mask=0;
    for (tries=1;;++tries) {
        mask=0;
        for (unsigned d=0;d<4;++d) {
            domains[d].reason=caiCheckDomain(domains[d],d);
            if (!domains[d].reason) mask|=1u<<d;
        }
        if ((mask==15 && __atomic_load_n(&processor_avail_count,__ATOMIC_ACQUIRE)==8) || tries==8) return mask;
        IOSleep(40);
    }
}

void census(void *, wait_result_t) {
    const unsigned size=cai_scan_size();
    void *buffer=IOMalloc(size);
    if (buffer) {
        bzero(buffer,size);
        unsigned enabled=0;
        const bool watch=PE_parse_boot_argn("cai-t",&enabled,sizeof(enabled)) && enabled==1;
        // Reuse the census worker rather than adding sleeps to the input or compositor threads.
        for(unsigned n=0;n<(watch?120u:36u);++n) {
            if(watch) for(unsigned j=0;j<100;++j) {
                IOSleep(100);
                cai_overlay_tick();
            } else IOSleep(10000);
            if(n<36) cai_scan_threads(buffer);
            else cai_overlay_refresh();
        }
        IOFree(buffer,size);
    } else {
        IOLog("cai-cpu: thread scan allocation failed\n");
    }
    thread_terminate(current_thread());
}
void observe(void *, wait_result_t) {
    cai_widget_setup();
    Domain domains[4] = {};
    unsigned trace = 0;
    const bool diagnostics = PE_parse_boot_argn("cai-t", &trace, sizeof(trace)) && trace == 1;
    uint64_t previous[8] = {}, last = 0;
    unsigned logMs = 0;
    IOSleep(12000);
    unsigned tries = 0;
    const unsigned qualified = caiQualifyAll(domains, tries);
    IOLog("cai-opp: qualified=%u cores=%u reason=%u/%u/%u/%u tries=%u prime=%u row=%u maximum=%u\n",
        qualified, unsigned(__atomic_load_n(&processor_avail_count, __ATOMIC_ACQUIRE)),
        domains[0].reason, domains[1].reason, domains[2].reason, domains[3].reason,
        tries, domains[2].vote, domains[2].row, domains[2].top);
    if (qualified == 15 && __atomic_load_n(&processor_avail_count, __ATOMIC_ACQUIRE) == 8) {
        opd2404_thermal_start();
        IOSleep(100);
        if (__atomic_load_n(&processor_avail_count, __ATOMIC_ACQUIRE) == 8) opd2404_cpufreq_start();
    }
    for (unsigned n = 0;; ++n) {
        if (__atomic_load_n(&processor_avail_count, __ATOMIC_ACQUIRE) != 8) goto stop;
        int t = native_battery_stats[4];
        int32_t socMax = 0;
        for (unsigned td = 0; td < 5u; ++td) {
            int32_t tm = __atomic_load_n(&opd2404_thermal_now[td], __ATOMIC_RELAXED);
            if (tm > socMax && tm < 150000) socMax = tm;
        }
        static unsigned warmLevel = 0;
        unsigned battWarm = warmLevel;
        if (t <= 0 || t >= 4500) battWarm = 2;
        else if (t >= 4200) { if (battWarm < 1 || t <= 4300) battWarm = 1; }
        else if (t <= 4000) battWarm = 0;
        else if (battWarm >= 2 && t <= 4300) battWarm = 1;
        // v520: Raise SM8650 SoC TSENS warm thresholds to 84/92 C (hysteresis 80/88 C) so
        // normal 70-82 C interactive scrolling never gets strangled down to 1.48 GHz.
        unsigned socWarm = warmLevel;
        if (socMax >= 92000) socWarm = 2;
        else if (socMax >= 84000) { if (socWarm < 1 || socMax <= 88000) socWarm = 1; }
        else if (socMax > 0 && socMax <= 80000) socWarm = 0;
        else if (socWarm >= 2 && socMax > 0 && socMax <= 88000) socWarm = 1;
        warmLevel = battWarm > socWarm ? battWarm : socWarm;
        __atomic_store_n(&cai_v471_warm, warmLevel, __ATOMIC_RELEASE);

        const bool dispAsleep = opd2404_gop_asleep();
        const unsigned sleepMs = dispAsleep ? ((warmLevel == 0 && !diagnostics) ? 2500u : 1000u) : 200u;
        if (diagnostics) logMs += sleepMs;
        if (diagnostics && (n == 0 || logMs >= 30000u)) {
            logMs = 0;
            unsigned busy[8] = {}, refused = 0;
            uint64_t now = mach_absolute_time(), elapsed = now - last;
            bool valid = last && elapsed;
            last = now;
            for (int i = 0; i < 8; ++i) {
                uint64_t idle = sheng_cpu_idle_mach(i), delta = idle - previous[i];
                if (idle < previous[i]) valid = false;
                if (valid && delta < elapsed) busy[i] = static_cast<unsigned>((elapsed - delta) * 100 / elapsed);
                previous[i] = idle;
                refused += sheng_idle_disallowed[i];
            }
            IOLog("cai-cpu: n=%u busy=%u/%u/%u/%u/%u/%u/%u/%u refused=%u ipi=%llu batt=%d/%d warm=%u soc=%d\n",
                n, busy[0], busy[1], busy[2], busy[3], busy[4], busy[5], busy[6], busy[7],
                refused, (unsigned long long)armcpu_ipi_sent, native_battery_stats[3], t, warmLevel, socMax);
        }
        IOSleep(sleepMs);
    }
stop:
    IOLog("cai-cpu: stopped, no further votes\n");
    for (auto &d:domains) if (d.map) d.map->release();
    thread_terminate(current_thread());
}
}
extern "C" void sheng_cpufreq_probe(void) {
    unsigned enable=0;
    if (!PE_parse_boot_argn("cai-dvfs",&enable,sizeof(enable)) || enable!=1) return;
    thread_t thread=nullptr;
    unsigned censusEnable=0;
    if (PE_parse_boot_argn("cai-t",&censusEnable,sizeof(censusEnable)) && censusEnable==1) {
        if (kernel_thread_start(census,nullptr,&thread)==KERN_SUCCESS) thread_deallocate(thread);
    }
    if (kernel_thread_start(observe,nullptr,&thread)==KERN_SUCCESS) thread_deallocate(thread);
    else IOLog("cai-cpu: thread creation failed\n");
}
