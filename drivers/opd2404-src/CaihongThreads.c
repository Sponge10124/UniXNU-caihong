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
    // Only called on the existing cai-t=1 diagnostic worker. Keep slot 0
    // for a bounded tail after the high-rate burst. Do not add timer wakes.
    static unsigned idleTicks;
    if(touch!=previous){
        // A slow tail delta must not be counted in the next high-rate burst.
        if(!pos && !left)cai_clients[0].thread=0;
        previous=touch;left=40;idleTicks=1500;
    }
    if(!left && !pos) {
        if(idleTicks && --idleTicks%10u==0 && cai_clients[0].pid>0) {
            uint32_t packed=cai_sample_client(0);
            uint64_t ns=0;
            absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
            char buf[124];
            snprintf(buf,sizeof(buf),"cai-ax-tail: ms=%llu sample=%u frames=%u",
                ns/1000000,packed,__atomic_load_n(&opd2404_direct_latches,__ATOMIC_RELAXED));
            cai_cpu_log(buf);
        }
        return;
    }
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

// OPD2404: restrict only sustained background work by these two extensions
// during startup. No scheduler hook, kernel thread, process census or retained
// task pointer. This is included at the end of the board's CaihongThreads.c.
#ifndef CAI_WIDGET_HOST_TEST
#include <kern/thread_call.h>
#include <kern/policy_internal.h>
#include <pexpert/pexpert.h>
extern uint64_t proc_uniqueid(proc_t);
extern int proc_pidversion(proc_t);
#endif

void cai_widget_launch(proc_t);
void cai_widget_setup(void);

struct cai_widget {
    const char *name;
    thread_call_t call;
    unsigned occupied, hot;
    bool reported;
    int pid, version;
    uint64_t unique, sampled, cpu, stop, release;
};

static struct cai_widget cai_widgets[2] = {
    { .name = "WeatherWidget" }, { .name = "CalendarWidgetExtension" }
};
static uint64_t cai_widget_end;
static ledger_amount_t cai_widget_limit;
static bool cai_widget_trace;
#define CAI_WIDGET_PERIOD_NS 100000000ull

// task lock held. Never change Darwin role, priorities or the per-thread
// EXC_RESOURCE monitor. Skip visible apps, boosts and interactive work.
static bool cai_widget_background(task_t t) {
    const struct task_effective_policy eff = t->effective_policy;
    if (!t->active || t->pidsuspended || t->user_stop_count || t->requested_policy.trp_boosted ||
        eff.tep_terminated || eff.tep_qos_ui_is_urgent ||
        (t->rusage_cpu_flags & TASK_RUSECPU_FLAGS_DEADLINE)) return false;
    switch (eff.tep_role) {
    case TASK_DARWINBG_APPLICATION:
    case TASK_NONUI_APPLICATION:
    case TASK_THROTTLE_APPLICATION:
        break;
    case TASK_UNSPECIFIED:
        if (!(eff.tep_darwinbg || eff.tep_lowpri_cpu || eff.tep_sup_active ||
              eff.tep_coalition_bg || (eff.tep_qos_clamp && eff.tep_qos_clamp <= THREAD_QOS_UTILITY)))
            return false;
        break;
    default:
        // TASK_BACKGROUND_APPLICATION can still be visible (non-focal).
        return false;
    }
    thread_t th;
    queue_iterate(&t->threads, th, thread_t, task_threads) {
        // An idle event loop can retain high QoS indefinitely. Conversely
        // an active thread may itself be blocked by ledger_perform_blocking.
        if (th->effective_policy.thep_promote_above_task) return false;
        if (((th->state & TH_RUN) || (th->reason & AST_LEDGER)) &&
            (th->effective_policy.thep_qos >= THREAD_QOS_USER_INITIATED ||
             th->effective_policy.thep_qos_promote >= THREAD_QOS_USER_INITIATED ||
             th->effective_policy.thep_wi_driven)) return false;
    }
    return true;
}

// Stop scheduling new refills before restoring infinity. The reset also
// clears LEDGER_ACTION_BLOCK and wakes threads waiting for replenishment.
static void cai_widget_release(ledger_t l, ledger_entry_id_t key) {
    (void)ledger_disable_refill(l, key);
    (void)ledger_set_limit(l, key, LEDGER_LIMIT_INFINITY, 0);
}

// Use the native replenishing CPU ledger under task_lock as in task_set_cpuusage.
// Only claim an unbounded entry. A later system-wide task limit owns the entry
// unconditionally, even if it happens to use the same value. Setting infinity
// also clears automatic refill and blocking and wakes any ledger waiters.
static bool cai_widget_budget(task_t task, bool held, bool want) {
    ledger_amount_t old;
    ledger_t l = task->ledger;
    ledger_entry_id_t key = task_ledgers.cpu_time;
    if ((task->rusage_cpu_flags & TASK_RUSECPU_FLAGS_PROC_LIMIT) ||
        ledger_get_limit(l, key, &old) != KERN_SUCCESS) return false;
    if (held) {
        if (old != cai_widget_limit) return false;
        if (!want) cai_widget_release(l, key);
        return want;
    }
    if (!want || old != LEDGER_LIMIT_INFINITY ||
        ledger_set_limit(l, key, cai_widget_limit, 0) != KERN_SUCCESS) return false;
    if (ledger_set_period(l, key, CAI_WIDGET_PERIOD_NS) != KERN_SUCCESS ||
        ledger_set_blocking(l, key) != KERN_SUCCESS) {
        cai_widget_release(l, key);
        return false;
    }
    return true;
}

static void cai_widget_check(void *context, void *unused) {
    (void)unused;
    struct cai_widget *w = context;
    proc_t p = proc_find(w->pid);
    const bool held = w->release != 0;
    bool again = false;
    unsigned role = 0, background = 0, pct = 0;
    if (p && proc_uniqueid(p) == w->unique && proc_pidversion(p) == w->version) {
        task_t task = proc_task(p);
        if (task && task != kernel_task) {
            task_lock(task);
            const uint64_t now = mach_absolute_time();
            struct recount_times_mach times = recount_task_times(task);
            const uint64_t cpu = times.rtm_user + times.rtm_system;
            const uint64_t elapsed = now - w->sampled;
            const bool first = !w->sampled;
            if (!first && elapsed && cpu >= w->cpu) pct = (unsigned)((cpu-w->cpu) * 100 / elapsed);
            role = task->effective_policy.tep_role;
            background = cai_widget_background(task);
            w->cpu = cpu;
            w->sampled = now;
            w->hot = background && pct >= 65 ? w->hot+1 : 0;
            bool want = now < w->stop && background &&
                (held ? (now < w->release && pct >= 25) : w->hot >= 2);
            bool applied = cai_widget_budget(task, held, want);
            task_unlock(task);
            // One short episode per launch. End on cooldown, policy or
            // identity changes. Do not acquire again after system takeover.
            if (applied && !held) clock_interval_to_deadline(24, NSEC_PER_SEC, &w->release);
            again = applied || (!held && !want && now < w->stop);
            if (cai_widget_trace && ((!w->reported && pct >= 65) || held != applied || (want && !applied))) {
                w->reported=true;
                char row[144];
                snprintf(row,sizeof(row),"widget=%s pid=%d role=%u bg=%u cpu_pct=%u budget=%u",
                         w->name,w->pid,role,background,pct,applied?60u:0u);
                cai_cpu_log(row);
            }
        }
    }
    if (p) proc_rele(p);
    if (!again) {
        __atomic_store_n(&w->occupied,0u,__ATOMIC_RELEASE);
        return;
    }
    uint64_t deadline;
    clock_interval_to_deadline(w->release ? 1u : 3u, NSEC_PER_SEC, &deadline);
    if (deadline > w->stop) deadline = w->stop;
    if (w->release && deadline > w->release) deadline = w->release;
    thread_call_enter_delayed(w->call,deadline);
}

void cai_widget_setup(void) {
    unsigned enable=1, trace=0;
    if (PE_parse_boot_argn("cai-wgt",&enable,sizeof(enable)) && !enable) return;
    cai_widget_trace=PE_parse_boot_argn("cai-t",&trace,sizeof(trace)) && trace==1;
    uint64_t limit, end;
    nanoseconds_to_absolutetime(CAI_WIDGET_PERIOD_NS * 60 / 100, &limit);
    if (!limit) return;
    cai_widget_limit=(ledger_amount_t)limit;
    for (unsigned i=0;i<2;++i) {
        struct cai_widget *w = &cai_widgets[i];
        w->call = thread_call_allocate_with_options(cai_widget_check, w,
            THREAD_CALL_PRIORITY_USER, THREAD_CALL_OPTIONS_ONCE);
    }
    clock_interval_to_deadline(300, NSEC_PER_SEC, &end);
    __atomic_store_n(&cai_widget_end,end,__ATOMIC_RELEASE);
}

// No task lookup, allocation, logging or blocking from the exec path.
void cai_widget_launch(proc_t p) {
    uint64_t end = __atomic_load_n(&cai_widget_end,__ATOMIC_ACQUIRE);
    if (!end) return;
    const char *name = proc_best_name(p);
    struct cai_widget *w = &cai_widgets[name[0] == 'C'];
    if (strcmp(name,w->name) || !w->call) return;
    uint64_t now = mach_absolute_time(), next, stop;
    task_t task = proc_task(p);
    if (now >= end || !task || task==kernel_task || !task_get_platform_binary(task)) return;
    clock_interval_to_deadline(3, NSEC_PER_SEC, &next);
    if (next >= end || __atomic_exchange_n(&w->occupied,1u,__ATOMIC_ACQ_REL)) return;
    clock_interval_to_deadline(90, NSEC_PER_SEC, &stop);
    w->pid=proc_pid(p);
    w->version=proc_pidversion(p);
    w->unique=proc_uniqueid(p);
    w->hot=0;
    w->reported=false;
    // Take the first baseline asynchronously. An exec may have accumulated
    // CPU time before activation and must not be mistaken for a hot window.
    w->sampled=w->cpu=w->release=0;
    w->stop=stop<end?stop:end;
    thread_call_enter_delayed(w->call,next);
}
