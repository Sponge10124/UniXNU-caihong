// SPDX-License-Identifier: MIT
// Same task locking and recount API as BootUiTraceProbe.c. One writer, no thread pointers retained.
#include <kern/task.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <kern/misc_protos.h>
#include <kern/processor.h>
#include <vm/vm_protos.h>
#include <string.h>

struct proc;
typedef struct proc *proc_t;
int proc_pid(proc_t);
task_t proc_task(proc_t);
void proc_iterate(unsigned,int (*)(proc_t,void *),void *,int (*)(proc_t,void *),void *);
extern volatile uint32_t native_usb_stats[54];
extern void cai_cpu_log(const char *);
void cai_scan_threads(void *buffer);
unsigned cai_scan_size(void);

struct usage_slot { uint64_t tid, time; unsigned generation; };
static struct usage_slot *seen;
unsigned cai_scan_size(void) { return 8192*sizeof(*seen); }
static unsigned generation, missed;
struct hot { uint64_t time, tid; int pid, core; char name[32]; };
static struct hot top[8];
static uint64_t locTotal, locMax;
static unsigned locMatched, locSeen;

static void scan_task(task_t task, int pid, const char *name) {
    if (!task_lock_try(task)) { ++missed; return; }
    const int loc=pid && !strcmp(name,"locationd");
    if (loc) ++locSeen;
    thread_t th;
    queue_iterate(&task->threads,th,thread_t,task_threads) {
        if (th->state & TH_IDLE) continue;
        uint64_t tid=th->thread_id, now=recount_thread_time_mach(th);
        struct usage_slot *slot=NULL;
        for (unsigned i=0;i<64;++i) {
            struct usage_slot *s=&seen[(tid+i)&8191];
            if (s->tid==tid) { slot=s; break; }
            if (!slot && generation-s->generation>1) slot=s;
            if (!s->tid) { if (!slot) slot=s; break; }
        }
        if (!slot) { ++missed; continue; }
        uint64_t delta=slot->tid==tid && slot->generation+1==generation && now>=slot->time ? now-slot->time : 0;
        *slot=(struct usage_slot){tid,now,generation};
        if (loc && delta) {
            locTotal+=delta;
            if (delta>locMax) locMax=delta;
            ++locMatched;
        }
        if (delta<=top[7].time) continue;
        unsigned k=7;
        while (k && top[k-1].time<delta) { top[k]=top[k-1]; --k; }
        processor_t last=th->last_processor;
        top[k]=(struct hot){.time=delta,.tid=tid,.pid=pid,.core=last?(int)last->cpu_id:-1};
        char thread_name[64]={0};
        if (!pid) thread_get_thread_name(th,thread_name);
        thread_name[63]=0;
        strlcpy(top[k].name,thread_name[0]?thread_name:name,sizeof(top[k].name));
    }
    task_unlock(task);
}
// Runs only from the existing low-rate census thread. Never retain a task,
// thread, wait address, input value or message. A wait sample is not a timeout.
extern proc_t proc_find(int);
extern int proc_rele(proc_t);
extern volatile uint32_t native_hid_input_events[8];
extern uint32_t opd2404_direct_latches;
static const char *const cai_names[]={"assistivetouchd","InputUI","SpringBoard","backboardd","Preferences","Spotlight"};
enum { CAI_CLIENTS=6, CAI_MISSING=254, CAI_BUSY=253, CAI_RUN=252, CAI_OTHER=251 };
struct cai_observe {
    int pid;
    uint32_t switches;
    uint64_t thread,cpu;
    uint32_t record[4];
};
static struct cai_observe cai_clients[CAI_CLIENTS];
static void cai_register_client(int pid, const char *name) {
    if(!name || pid<=0) return;
    for(unsigned i=0;i<CAI_CLIENTS;i++) {
        if(!strcmp(name,cai_names[i]) && cai_clients[i].pid!=pid) {
            cai_clients[i].thread=0;
            cai_clients[i].pid=pid;
        }
    }
}
// Refresh the numeric lookups only after the normal whole-task census ends.
static int cai_remember_proc(proc_t p,void *arg) {
    (void)arg;
    cai_register_client(proc_pid(p),proc_best_name(p));
    return 0;
}
void cai_overlay_refresh(void);
void cai_overlay_refresh(void) {
    proc_iterate((1U<<0)|(1U<<2),cai_remember_proc,NULL,NULL,NULL);
}
// Upper byte = block hint or special state. Next byte = capped context
// switches, low 16 bits = CPU use in 10 us units. 0xffff denotes no delta.
static uint32_t cai_pack(uint32_t kind, uint32_t switches, uint64_t ns, bool valid) {
    if(!valid)return (kind<<24)|65535;
    return (kind<<24)|((switches>255?255:switches)<<16)|
        (ns>=655340000?65534:(uint32_t)(ns/10000));
}
static uint32_t cai_sample_client(unsigned i) {
    struct cai_observe *s=&cai_clients[i];
    uint32_t kind=CAI_MISSING,sw=0;
    uint64_t id=0,time=0,delta=0;
    proc_t p=s->pid>0?proc_find(s->pid):NULL;
    if(p) {
        const char *name=proc_best_name(p);
        task_t task=(name && !strcmp(name,cai_names[i]))?proc_task(p):TASK_NULL;
        if(task && task!=kernel_task) {
            uint64_t wait_tid = 0;
            uint32_t wait_hint = 0, wait_sw = 0, total_th = 0, waiting_th = 0;
            if(task_lock_try(task)) {
                thread_t th;
                queue_iterate(&task->threads,th,thread_t,task_threads) {
                    ++total_th;
                    const int state=th->state;
                    if(th->thread_tag&THREAD_TAG_MAINTHREAD) {
                        kind=(state&TH_WAIT)?(uint8_t)th->block_hint:((state&TH_RUN)?CAI_RUN:CAI_OTHER);
                        sw=th->c_switch;
                        time=recount_thread_time_mach(th);
                        id=th->thread_id;
                        if(i!=0) break;
                    } else if(i==0 && (state&TH_WAIT)) {
                        ++waiting_th;
                        if(!wait_tid && th->block_hint) {
                            wait_tid=th->thread_id;
                            wait_hint=(uint8_t)th->block_hint;
                            wait_sw=th->c_switch;
                        }
                    }
                }
                task_unlock(task);
            } else kind=CAI_BUSY;
            if(i==0 && wait_tid) {
                static uint32_t ax_log_div;
                if((++ax_log_div & 7u) == 1u) {
                    char axrow[144];
                    snprintf(axrow,sizeof(axrow),"cai-ax-wait: pid=%d main=%u wait_tid=%llx hint=%u sw=%u th=%u/%u",
                        s->pid,kind,wait_tid,wait_hint,wait_sw,waiting_th,total_th);
                    cai_cpu_log(axrow);
                }
            }
        }
        proc_rele(p);
    }
    bool valid=id && s->thread==id && time>=s->cpu && sw>=s->switches;
    if(valid)absolutetime_to_nanoseconds(time-s->cpu,&delta);
    const uint32_t result=cai_pack(kind,sw-s->switches,delta,valid);
    s->thread=id;
    s->cpu=time;
    s->switches=sw;
    return result;
}
void cai_overlay_tick(void);
void cai_overlay_tick(void) {
    static uint32_t previous,left,pos,seq;
    static uint64_t start;
    uint32_t touch=native_hid_input_events[6];
    if(touch!=previous){previous=touch;left=40;}
    if(!left && !pos)return;
    if(!pos)start=mach_absolute_time();
    if(left)--left;
    for(unsigned i=0;i<CAI_CLIENTS;i++)cai_clients[i].record[pos]=cai_sample_client(i);
    if(++pos!=4)return;
    pos=0;
    uint64_t a=0,b=0;
    absolutetime_to_nanoseconds(start,&a);
    absolutetime_to_nanoseconds(mach_absolute_time(),&b);
    ++seq;
    const uint32_t frames=__atomic_load_n(&opd2404_direct_latches,__ATOMIC_RELAXED);
    for(unsigned i=0;i<CAI_CLIENTS;i++) {
        uint32_t *r=cai_clients[i].record;
        if((r[0]>>24)==CAI_MISSING && (r[1]>>24)==CAI_MISSING &&
           (r[2]>>24)==CAI_MISSING && (r[3]>>24)==CAI_MISSING)continue;
        char row[196];
        snprintf(row,sizeof(row),"cai-overlay: seq=%u slot=%u start=%llu end=%llu frames=%u a=%u b=%u c=%u d=%u",
            seq,i,a/1000000,b/1000000,frames,r[0],r[1],r[2],r[3]);
        cai_cpu_log(row);
    }
    if(!left)for(unsigned i=0;i<CAI_CLIENTS;i++)cai_clients[i].thread=0;
}
static int scan_proc(proc_t p,void *unused) {
    task_t task=proc_task(p);
    if (task && task!=kernel_task) {
        cai_register_client(proc_pid(p),proc_best_name(p));
        scan_task(task,proc_pid(p),proc_best_name(p));
    }
    return 0;
}
void cai_scan_threads(void *buffer) {
    seen=buffer;
    static uint64_t last;
    static uint32_t irq;
    uint64_t now=mach_absolute_time(), span=now-last, ns=0;
    uint32_t count=native_usb_stats[11];
    last=now;
    locTotal=locMax=locSeen=locMatched=0;
    ++generation;
    missed=0;
    memset(top,0,sizeof(top));
    scan_task(kernel_task,0,"kernel");
    proc_iterate((1U<<0)|(1U<<2),scan_proc,NULL,NULL,NULL);
    char line[160];
    uint64_t peak=0,total=0,period=0;
    absolutetime_to_nanoseconds(locMax,&peak);
    absolutetime_to_nanoseconds(locTotal,&total);
    absolutetime_to_nanoseconds(span,&period);
    if(generation>1){
        snprintf(line,sizeof(line),"location=%u scan=%u matched=%u span_ms=%llu peak_ms=%llu total_ms=%llu missed=%u",
            locSeen,generation,locMatched,period/1000000,peak/1000000,total/1000000,missed);
        cai_cpu_log(line);
    }
    absolutetime_to_nanoseconds(span,&ns);
    snprintf(line,sizeof(line),"scan=%u ms=%llu usb=%u missed=%u",generation,ns/1000000,count-irq,missed);
    irq=count;
    cai_cpu_log(line);
    for (unsigned i=0;i<8 && top[i].time;++i) {
        struct hot *h=&top[i];
        absolutetime_to_nanoseconds(h->time,&ns);
        snprintf(line,sizeof(line),"scan=%u pid=%d tid=%llx last=%d ms=%llu name=%s",generation,h->pid,h->tid,h->core,ns/1000000,h->name);
        cai_cpu_log(line);
    }
}
