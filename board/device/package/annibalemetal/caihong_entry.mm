/*
 * caihong_entry.mm — UniXNU NativeAdrenoMetal.bundle 入口与 fb-gpu=1 NEON 扫描输出线程
 *
 * 将 HackiOS 的 AnnibaleMetalDevice 暴露为 UniXNU 查找的 NativeAdrenoMetalDevice，
 * 并在 backboardd 中启动 8 核 ARM64 NEON FP16 + Write-Combine 顺序扫描输出线程。
 */
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#include <arm_neon.h>
#include "NativeGOPWire.h"
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <os/log.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>

@interface AnnibaleMetalDevice : NSObject
- (instancetype)initWithAcceleratorPort:(io_service_t)port;
@end

@interface NativeAdrenoMetalDevice : AnnibaleMetalDevice
@end

namespace {

constexpr uint32_t kHandoffOpenType     = 0x4148u;
constexpr uint32_t kHandoffMethodMode = 0x7000u + NGP_METHOD_MODE;
constexpr uint32_t kHandoffMethodWait = 0x7000u + NGP_METHOD_WAIT_SWAP;
constexpr uint32_t kHandoffMethodDone = 0x7000u + NGP_METHOD_COMPLETE_SWAP;
constexpr uint32_t kScanoutMemoryType = 0x5343u;
constexpr uint32_t kScanoutMapOptions = kIOMapAnywhere | kIOMapWriteCombineCache;

static uint8_t *gStage = nullptr;
static size_t gStageCap = 0;

static void convert_rgha_row_neon(uint8_t *dst_row, const uint16_t *src_row, uint32_t w) {
    uint32_t x = 0;
    const float32x4_t v_zero = vdupq_n_f32(0.0f);
    const float32x4_t v_255  = vdupq_n_f32(255.0f);
    const float32x4_t v_half = vdupq_n_f32(0.5f);
    for (; x + 4 <= w; x += 4) {
        uint16x4x4_t px = vld4_u16(src_row + (size_t)x * 4u);
        float32x4_t r = vcvt_f32_f16(vreinterpret_f16_u16(px.val[0]));
        float32x4_t g = vcvt_f32_f16(vreinterpret_f16_u16(px.val[1]));
        float32x4_t b = vcvt_f32_f16(vreinterpret_f16_u16(px.val[2]));
        r = vminq_f32(vmaxq_f32(r, v_zero), vdupq_n_f32(1.0f));
        g = vminq_f32(vmaxq_f32(g, v_zero), vdupq_n_f32(1.0f));
        b = vminq_f32(vmaxq_f32(b, v_zero), vdupq_n_f32(1.0f));
        uint32x4_t ri = vcvtq_u32_f32(vmlaq_f32(v_half, r, v_255));
        uint32x4_t gi = vcvtq_u32_f32(vmlaq_f32(v_half, g, v_255));
        uint32x4_t bi = vcvtq_u32_f32(vmlaq_f32(v_half, b, v_255));
        uint8x8x4_t out;
        out.val[0] = vqmovn_u16(vcombine_u16(vqmovn_u32(bi), vqmovn_u32(bi)));
        out.val[1] = vqmovn_u16(vcombine_u16(vqmovn_u32(gi), vqmovn_u32(gi)));
        out.val[2] = vqmovn_u16(vcombine_u16(vqmovn_u32(ri), vqmovn_u32(ri)));
        out.val[3] = vdup_n_u8(0xff);
        uint8_t tmp[32];
        vst4_u8(tmp, out);
        memcpy(dst_row + (size_t)x * 4u, tmp, 16);
    }
    for (; x < w; ++x) {
        const __fp16 *p = reinterpret_cast<const __fp16 *>(src_row + (size_t)x * 4u);
        auto clamp8 = [](float v) -> uint8_t {
            if (v <= 0.0f) return 0;
            if (v >= 1.0f) return 255;
            return static_cast<uint8_t>(v * 255.0f + 0.5f);
        };
        dst_row[x * 4u + 0] = clamp8(static_cast<float>(p[2]));
        dst_row[x * 4u + 1] = clamp8(static_cast<float>(p[1]));
        dst_row[x * 4u + 2] = clamp8(static_cast<float>(p[0]));
        dst_row[x * 4u + 3] = 0xff;
    }
}

static bool present_swap(const NGPMode &mode, void *scanout_base, const NGPSwap &swap) {
    if (!scanout_base || !swap.address || !swap.width || !swap.height) return false;
    const bool is_fp16 = swap.format == NGP_RGBA16F_ENCODED || swap.format == NGP_RGBA16F_LINEAR;
    if (!is_fp16 && swap.format != NGP_BGRX8888) return false;
    const uint64_t row = uint64_t(swap.width) * (is_fp16 ? 8 : 4);
    if (swap.stride < row || swap.bytes < row || swap.height - 1 > (swap.bytes - row) / swap.stride)
        return false;
    const uint32_t dst_w = static_cast<uint32_t>(mode.width);
    const uint32_t dst_h = static_cast<uint32_t>(mode.height);
    const uint32_t copy_w = swap.width < dst_w ? swap.width : dst_w;
    const uint32_t copy_h = swap.height < dst_h ? swap.height : dst_h;
    const size_t total_bytes = (size_t)mode.stride * (size_t)dst_h;
    if (gStageCap < total_bytes) {
        free(gStage);
        gStage = static_cast<uint8_t *>(aligned_alloc(64, (total_bytes + 63u) & ~63u));
        gStageCap = gStage ? total_bytes : 0;
    }
    if (!gStage) return false;
    if (copy_w != dst_w || copy_h != dst_h) memset(gStage, 0, total_bytes);

    const uint8_t *src_base = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(swap.address));
    const size_t src_stride = static_cast<size_t>(swap.stride);
    const size_t dst_stride = static_cast<size_t>(mode.stride);
    constexpr size_t kStripes = 8;
    dispatch_queue_t q = dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0);
    dispatch_apply(kStripes, q, ^(size_t s) {
        const uint32_t y0 = static_cast<uint32_t>((size_t)copy_h * s / kStripes);
        const uint32_t y1 = static_cast<uint32_t>((size_t)copy_h * (s + 1) / kStripes);
        for (uint32_t y = y0; y < y1; ++y) {
            uint8_t *drow = gStage + (size_t)y * dst_stride;
            const uint8_t *srow = src_base + (size_t)y * src_stride;
            if (is_fp16) {
                convert_rgha_row_neon(drow, reinterpret_cast<const uint16_t *>(srow), copy_w);
            } else {
                memcpy(drow, srow, (size_t)copy_w * 4u);
            }
        }
    });

    /* 单次顶部到底部 64 字节 Write-Combine 顺序扫写 */
    memcpy(scanout_base, gStage, total_bytes);
    return true;
}

static void *handoff_thread_main(void *arg) {
    io_service_t port = static_cast<io_service_t>(reinterpret_cast<uintptr_t>(arg));
    io_connect_t conn = 0;
    kern_return_t kr = kIOReturnError;
    for (int i = 0; i < 30; ++i) {
        kr = IOServiceOpen(port, mach_task_self(), kHandoffOpenType, &conn);
        if (kr == KERN_SUCCESS && conn) break;
        conn = 0;
        usleep(200000);
    }
    IOObjectRelease(port);
    if (kr != KERN_SUCCESS || !conn) {
        os_log_error(OS_LOG_DEFAULT, "CaihongAnnibaleMetal: handoff open 0x4148 failed kr=0x%x", kr);
        return nullptr;
    }

    NGPMode mode{};
    size_t mode_sz = sizeof(mode);
    kr = IOConnectCallStructMethod(conn, kHandoffMethodMode, nullptr, 0, &mode, &mode_sz);
    if (kr != KERN_SUCCESS || mode_sz != sizeof(mode) || mode.version != NGP_VERSION ||
        mode.format != NGP_BGRX8888 || !mode.width || !mode.height || mode.width > UINT32_MAX ||
        mode.height > UINT32_MAX || mode.stride < mode.width * 4 || mode.height > mode.bytes / mode.stride) {
        os_log_error(OS_LOG_DEFAULT, "CaihongAnnibaleMetal: handoff mode failed kr=0x%x", kr);
        IOServiceClose(conn);
        return nullptr;
    }

    mach_vm_address_t fb_addr = 0;
    mach_vm_size_t fb_len = 0;
    kr = IOConnectMapMemory64(conn, kScanoutMemoryType, mach_task_self(), &fb_addr, &fb_len, kScanoutMapOptions);
    if (kr != KERN_SUCCESS || !fb_addr || fb_len < mode.bytes) {
        os_log_error(OS_LOG_DEFAULT, "CaihongAnnibaleMetal: scanout map failed kr=0x%x len=%llu",
                     kr, (unsigned long long)fb_len);
        IOServiceClose(conn);
        return nullptr;
    }

    os_log(OS_LOG_DEFAULT, "CaihongAnnibaleMetal: scanout handoff ACTIVE %llux%llu stride=%llu WC",
           (unsigned long long)mode.width, (unsigned long long)mode.height, (unsigned long long)mode.stride);

    void *scanout_base = reinterpret_cast<void *>(static_cast<uintptr_t>(fb_addr));
    for (;;) {
        NGPWait wait_req{ .timeout_ms = 500 };
        NGPSwap swap{};
        size_t swap_sz = sizeof(swap);
        kr = IOConnectCallStructMethod(conn, kHandoffMethodWait, &wait_req, sizeof(wait_req), &swap, &swap_sz);
        if (kr != KERN_SUCCESS) {
            if (kr != kIOReturnTimeout) usleep(10000);
            continue;
        }
        const bool ok = swap_sz == sizeof(swap) && present_swap(mode, scanout_base, swap);
        NGPComplete done{ .sequence = swap.sequence, .status = ok ? 0u : 1u, .reserved = 0 };
        kr = IOConnectCallStructMethod(conn, kHandoffMethodDone, &done, sizeof(done), nullptr, nullptr);
        if (kr != KERN_SUCCESS) {
            os_log_error(OS_LOG_DEFAULT, "CaihongAnnibaleMetal: complete failed 0x%x", kr);
            break;
        }
    }
    IOServiceClose(conn);
    return nullptr;
}

static void start_handoff_if_backboardd(io_service_t port) {
    if (strcmp(getprogname(), "backboardd") != 0) return;
    static bool started = false;
    if (__atomic_exchange_n(&started, true, __ATOMIC_ACQ_REL)) return;
    IOObjectRetain(port);
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 1u << 20);
    if (pthread_create(&th, &attr, handoff_thread_main, reinterpret_cast<void *>(static_cast<uintptr_t>(port)))) {
        IOObjectRelease(port);
        __atomic_store_n(&started, false, __ATOMIC_RELEASE);
    }
    pthread_attr_destroy(&attr);
}

static bool is_process_allowed(const char *proc) {
    if (!proc || !*proc) return false;
    Dl_info info;
    char path[1024] = { 0 };
    if (dladdr(reinterpret_cast<const void *>(&is_process_allowed), &info) && info.dli_fname) {
        strlcpy(path, info.dli_fname, sizeof(path));
        char *slash = strrchr(path, '/');
        if (slash) {
            *slash = '\0';
            char *parent = strrchr(path, '/');
            if (parent) {
                strlcpy(parent + 1, "NativeAdrenoMetal.clients", sizeof(path) - (size_t)(parent + 1 - path));
                FILE *f = fopen(path, "r");
                if (f) {
                    char line[256];
                    bool matched = false;
                    while (fgets(line, sizeof(line), f)) {
                        size_t n = strcspn(line, "\r\n");
                        line[n] = '\0';
                        if (line[0] == '\0' || line[0] == '#') continue;
                        if (strcmp(line, "*") == 0 || strcmp(line, proc) == 0) {
                            matched = true;
                            break;
                        }
                    }
                    fclose(f);
                    return matched;
                }
            }
        }
    }
    return true;
}

static void crash_signal_handler(int sig, siginfo_t *si, void *uctx) {
    (void)uctx;
    char hdr[192];
    int n = snprintf(hdr, sizeof(hdr),
                     "\n=== CaihongAnnibaleMetal CRASH sig=%d code=%d addr=%p proc=%s pid=%d ===\n",
                     sig, si ? si->si_code : 0, si ? si->si_addr : nullptr,
                     getprogname(), (int)getpid());
    void *frames[48];
    int nframes = backtrace(frames, 48);
    int fd = open("/private/var/tmp/annibale-crash.log", O_WRONLY | O_CREAT | O_APPEND | O_SYNC, 0644);
    if (fd >= 0) {
        if (n > 0) write(fd, hdr, (size_t)n);
        backtrace_symbols_fd(frames, nframes, fd);
        fsync(fd);
        close(fd);
    }
    if (n > 0) write(STDERR_FILENO, hdr, (size_t)n);
    backtrace_symbols_fd(frames, nframes, STDERR_FILENO);
    signal(sig, SIG_DFL);
    raise(sig);
}

static void install_crash_handler() {
    static bool installed = false;
    if (installed) return;
    installed = true;
    struct sigaction sa{};
    sa.sa_sigaction = crash_signal_handler;
    sa.sa_flags = SA_SIGINFO | SA_RESETHAND;
    sigemptyset(&sa.sa_mask);
    const int sigs[] = { SIGABRT, SIGSEGV, SIGBUS, SIGILL, SIGTRAP };
    for (int s : sigs) sigaction(s, &sa, nullptr);
    NSSetUncaughtExceptionHandler([](NSException *ex) {
        char buf[512];
        int n = snprintf(buf, sizeof(buf),
                         "\n=== CaihongAnnibaleMetal NSException %s: %s ===\n%s\n",
                         ex.name.UTF8String ?: "?", ex.reason.UTF8String ?: "?",
                         ex.callStackSymbols.description.UTF8String ?: "?");
        int fd = open("/private/var/tmp/annibale-crash.log", O_WRONLY | O_CREAT | O_APPEND | O_SYNC, 0644);
        if (fd >= 0) {
            if (n > 0) write(fd, buf, (size_t)n);
            fsync(fd);
            close(fd);
        }
        if (n > 0) write(STDERR_FILENO, buf, (size_t)n);
    });
}

} // namespace

__attribute__((constructor))
static void caihong_early_disable_compression() {
    setenv("CA_DISABLE_FRAMEBUFFER_COMPRESSION", "1", 1);
    const char *proc = getprogname();
    if (proc && !strcmp(proc, "iconservicesagent"))
        setenv("RWA_BUFFER_TEXTURE_COPY", "1", 1);
    setenv("FD_MESA_DEBUG", proc && !strcmp(proc, "iconservicesagent") ? "noubwc,inorder" : "noubwc", 1);
    CFPreferencesSetAppValue(CFSTR("CAEnableIOSurfaceCompression"), kCFBooleanFalse, kCFPreferencesCurrentApplication);
    CFPreferencesSetAppValue(CFSTR("CAEnableFramebufferCompression"), kCFBooleanFalse, kCFPreferencesCurrentApplication);
}

@implementation NativeAdrenoMetalDevice

- (instancetype)initWithAcceleratorPort:(io_service_t)port {
    const char *proc = getprogname();
    if (!is_process_allowed(proc)) {
        return nil;
    }
    install_crash_handler();
    self = [super initWithAcceleratorPort:port];
    if (self != nil) {
        os_log(OS_LOG_DEFAULT, "CaihongAnnibaleMetal: NativeAdrenoMetalDevice ready in %{public}s", proc);
        start_handoff_if_backboardd(port);
    }
    return self;
}

@end
