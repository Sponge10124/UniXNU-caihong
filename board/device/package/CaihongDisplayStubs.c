/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Minimal stubs for optional/sheng-only hooks referenced by NativeLegacyDisplay,
 * LegacyDisplayProbe and KeyStoreProbe on caihong (SM8650, software GOP display). */
#include <stdbool.h>
#include <stdint.h>

/* Unused sheng peripheral probes */
#if !defined(__arm64e__)
void native_touch_probe(void) {}
#endif

#if !defined(__arm64e__)
void sheng_gpu_power_probe(void) {}
#endif

#if !defined(__arm64e__)
void sheng_adsp_probe(void) {}
void sheng_battery_probe(void) {}
#endif

#ifndef CAIHONG_BUTTONS
void sheng_buttons_probe(void) {}
#endif



void sheng_board_clock_probe(void) {}
void sheng_ethernet_probe(void) {}
void sheng_gpu_pool_probe(void) {}
void sheng_keyboard_probe(void) {}
void sheng_sleep_probe(void) {}
void sheng_software_aes_probe(void) {}
void sheng_thermal_level_probe(void) {}
void sheng_thermal_probe(void) {}
#if !defined(__arm64e__)
void sheng_usb_probe(void) {}
#endif
void sheng_video_probe(void) {}

#if !defined(__arm64e__)
/* Optional boot-progress / UI trace hooks (CONFIG_XNU_BOOT_PROGRESS is off on 17.7.11) */
void boot_progress_cancel_scanout(void) {}
char boot_progress_ext[8][48];
int boot_progress_prepare_scanout(void) { return 1; }
int boot_progress_pulse_anchor(uintptr_t a, uint64_t b, unsigned c, unsigned d, unsigned e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    return 0;
}
void boot_progress_stage(const char *s) { (void)s; }
void boot_log_startup_result(const char *s, int r) { (void)s; (void)r; }
int boot_kthread_report_nth(const char *p, unsigned n, char *nm, unsigned nsz, char *out, unsigned osz)
{
    (void)p; (void)n; (void)nm; (void)nsz; (void)out; (void)osz;
    return 0;
}
void boot_ui_trace_begin(void) {}
void boot_ui_trace_publish(void) {}
void boot_ui_trace_role_peer(unsigned a, int b, const char *c) { (void)a; (void)b; (void)c; }
void boot_ui_trace_task(void *a, int b, const char *c, uint64_t d) { (void)a; (void)b; (void)c; (void)d; }
#endif

#if !defined(__arm64e__)
/* Optional Adreno GPU fence / trace hooks (software GOP presentation only) */
int native_gpu_trace_enabled(void) { return 0; }
void native_gpu_trace_record(uint32_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
}
void native_adreno_arm_display_watch(uint64_t a, uint64_t b) { (void)a; (void)b; }
void native_adreno_disarm_display_watch(void) {}
int native_adreno_fences(uint64_t *a, uint64_t *b) { (void)a; (void)b; return 0; }
int native_adreno_fences_detail(void *a, unsigned b) { (void)a; (void)b; return 0; }
void native_adreno_register_display_wake(void (*fn)(void *), void *ctx) { (void)fn; (void)ctx; }
int native_adreno_surface_fence(uint64_t a, uint64_t *b, uint64_t *c)
{
    (void)a; (void)b; (void)c;
    return 0;
}
#endif

/* Optional touch / hardware button hooks for NativeHidInput */
#ifndef CAIHONG_BUTTONS
void native_buttons_set_sink(void (*cb)(void *, uint32_t), void *ctx) { (void)cb; (void)ctx; }
#endif
#if !defined(__arm64e__)
void native_touch_set_sink(void (*cb)(void *), void *ctx) { (void)cb; (void)ctx; }
volatile uint32_t native_touch_seq, native_touch_count, native_touch_hid_reports;
volatile int native_touch_xs[12], native_touch_ys[12], native_touch_ids[12];
#endif

/* OriginalLegacySwapRequest field offsets (used by recordRejectedSwap diagnostic) */
const unsigned native_legacy_request_layout[6] = { 17, 81, 984, 996, 1008, 2944 };

#if defined(__arm64e__)
/* Optional diagnostic / peripheral weak-import stubs for iPadOS 27 (24A446) without Adreno/VPU/CpuFreq/Touch */
uint64_t cs_native4k_chunk_ticks, cs_native4k_record_ticks;
uint64_t cs_native4k_digest_wall[2], cs_native4k_digest_cpu[2], cs_native4k_digest_bytes[2];
bool ml_static_mfree_prepare(uintptr_t a, uintptr_t b) { (void)a; (void)b; return false; }
volatile uint32_t native_aes_fairplay_key_uses, native_aes_last_unsupported_selector;
volatile uint32_t native_aes_nonce_key_uses, native_aes_registered, native_aes_unsupported_key;
volatile uint32_t native_cpufreq_count;
void *native_cpufreq_ring = 0;
volatile uint32_t native_vmm_hide_hits;
unsigned long sheng_cpufreq_lut_snapshot_copy(void *a, unsigned long b) { (void)a; (void)b; return 0; }
void sheng_sched_note_gpu_client_thread(void) {}
unsigned long sheng_cpufreq_snapshot_text(char *a, unsigned long b) { (void)a; (void)b; return 0; }
bool (*sheng_pmu_fixup)(void *) = 0;
void (*sheng_sb_wait_hook)(unsigned, uint64_t, unsigned, int, uint32_t) = 0;
uint64_t sheng_sb_wait_tid = 0;
static volatile uint32_t caihong_apps_smmu_spin = 0;
bool cai_wlan_try_lock(void) {
    unsigned idle=0;
    return __atomic_compare_exchange_n(&caihong_apps_smmu_spin,&idle,1u,false,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED);
}
bool sm8550_apps_smmu_lock(void) {
    while (__atomic_exchange_n(&caihong_apps_smmu_spin, 1u, __ATOMIC_ACQUIRE)) {}
    return true;
}
void sm8550_apps_smmu_unlock(void) {
    __atomic_store_n(&caihong_apps_smmu_spin, 0u, __ATOMIC_RELEASE);
}
static volatile uint32_t caihong_gcc_spin = 0;
bool sm8550_gcc_update32(volatile uint32_t *reg, uint32_t clear, uint32_t set) {
    while (__atomic_exchange_n(&caihong_gcc_spin, 1u, __ATOMIC_ACQUIRE)) {}
    *reg = (*reg & ~clear) | set;
    __asm__ volatile("dsb sy" ::: "memory");
    __atomic_store_n(&caihong_gcc_spin, 0u, __ATOMIC_RELEASE);
    return true;
}
void (*sheng_unnest_hook)(uint64_t, uint64_t) = 0;
void (*sheng_user_exit_hook)(int, int, uint32_t, uint64_t, const char *, const char *) = 0;
void (*sheng_user_fault_hook)(int, const int64_t *, unsigned) = 0;
volatile uint32_t vt_host_error_stage, vt_host_errors, vt_host_frames_dropped;
volatile uint32_t vt_host_frames_in, vt_host_frames_out, vt_host_sessions;
volatile uint32_t vt_paravirt_messages, vt_paravirt_opens, vt_paravirt_refused, vt_paravirt_stage;
#endif
