/*
 * Native Darwin kernel backend for Turnip: talks to the NativeAdreno IOKit user client (NativeAdrenoABI.h, the version of the
 * header it is built with: 1 for the VM's NativeAdreno 805c7e4, 2 for Adreno830 natively; the kernel's Query must answer the same).
 * Modelled on tu_knl_kgsl.cc (no libdrm) and tu_knl_drm_msm.cc (the client chooses GPU addresses).
 * SPDX-License-Identifier: MIT
 */

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <IOKit/IOKitLib.h>
#include <dispatch/dispatch.h>
#include <mach/mach.h>
#include <notify.h>

#include "NativeAdrenoABI.h"
static_assert(NativeAdrenoAbiVersion == 2, "Native Adreno wire ABI v2 required");
static_assert(sizeof(NativeAdrenoAbiParams) == 24, "Native Adreno params layout");
static_assert(sizeof(NativeAdrenoAbiWaitFence) == 16, "Native Adreno fence layout");
static_assert(NativeAdrenoAbiMaxBuffers == 128, "Native Adreno submit limit");
#ifndef NATIVE_ADRENO_FENCE_PAGE_ABI
#define NATIVE_ADRENO_FENCE_PAGE_ABI 1
enum {
   NativeAdrenoFencePageType = 0x464Eu,
   NativeAdrenoFencePageMagic = (uint32_t)('F') << 24 | (uint32_t)('N') << 16 |
                                (uint32_t)('C') << 8 | (uint32_t)('1'),
   NativeAdrenoFencePageVersion = 2u,
   NativeAdrenoFenceFlagLost = 1u << 0,
   NativeAdrenoFenceFlagPolling = 1u << 1,
   NativeAdrenoFenceFlagRecovering = 1u << 2,
};
struct NativeAdrenoAbiFencePage {
   uint32_t magic;
   uint32_t version;
   uint32_t retired;
   uint32_t flags;
   uint32_t epoch;
   uint32_t reserved;
};
#endif
static_assert(sizeof(NativeAdrenoAbiFencePage) == 24, "Native Adreno fence page layout");


#include "util/os_time.h"
#include "util/u_atomic.h"
#include "util/rb_tree.h"
#include "util/timespec.h"
#include "util/u_debug.h"
#include "util/u_vector.h"
#include "vk_util.h"

#include "tu_cmd_buffer.h"
#include "tu_cs.h"
#include "tu_device.h"
#include "tu_dynamic_rendering.h"
#include "tu_knl.h"
#include "tu_queue.h"
#include "tu_rmv.h"

#include <map>
#include <mutex>
#include <unordered_set>

/* TU_DARWIN_CHECK_IBS: before a submission goes, every GPU address the command processor will follow from it -- an indirect buffer,
 * a draw state group, an index buffer, an indirect draw's arguments and count -- must lie in a BO that is live then, read from the
 * command streams as they stand (indirect buffers and draw states followed three levels deep, each one once). 1 reports what does
 * not; 2 also refuses the submission (the device is lost) instead of letting the GPU fault on it. An Adreno 840 faulted with the CP
 * reading an indirect buffer, or the DDE an index or argument, at addresses no BO has (0x3f7ac000, 0x2a9c0000, 0, 0x14e1444c0):
 * whether such an address was in the stream when it was submitted, or came there after, is what this tells. */
static int dwc_mode = -1;
static std::mutex dwc_lock;
static std::map<uint64_t, struct tu_bo *> dwc_bos;   /* by iova: every live BO */
static unsigned dwc_reported;

static int
darwin_check_mode(void)
{
   if (dwc_mode < 0)
      dwc_mode = (int)debug_get_num_option("TU_DARWIN_CHECK_IBS", 0);
   return dwc_mode;
}

static void
darwin_check_bo_live(struct tu_bo *bo, bool live)
{
   if (!darwin_check_mode() || !bo->iova)
      return;
   std::lock_guard<std::mutex> guard(dwc_lock);
   if (live) {
      dwc_bos[bo->iova] = bo;
      return;
   }
   auto it = dwc_bos.find(bo->iova);
   if (it != dwc_bos.end() && it->second == bo)
      dwc_bos.erase(it);
}

/* The live BO that holds [va, va + bytes), or NULL; with dwc_lock held. */
static struct tu_bo *
dwc_find(uint64_t va, uint64_t bytes)
{
   auto it = dwc_bos.upper_bound(va);
   if (it == dwc_bos.begin())
      return NULL;
   --it;
   struct tu_bo *bo = it->second;
   return va >= bo->iova && va + bytes <= bo->iova + bo->size ? bo : NULL;
}

static unsigned
dwc_scan(const uint32_t *dw, uint32_t count, uint64_t iova, unsigned level, std::unordered_set<uint64_t> &seen)
{
   unsigned bad = 0;
   auto report = [&](const char *what, uint32_t at, uint64_t va, uint64_t bytes) {
      ++bad;
      if (dwc_reported++ >= 20)
         return;
      auto near = dwc_bos.upper_bound(va);
      struct tu_bo *below = near == dwc_bos.begin() ? NULL : std::prev(near)->second;
      struct tu_bo *above = near == dwc_bos.end() ? NULL : near->second;
      mesa_loge("TU_DARWIN_CHECK_IBS: %s at 0x%" PRIx64 " (+0x%" PRIx64 " bytes) has no live BO: packet at dword %u of the level-%u "
                "stream at 0x%" PRIx64 ", header 0x%08x; nearest BOs [0x%" PRIx64 " +0x%" PRIx64 " %s] and [0x%" PRIx64 " %s]",
                what, va, bytes, at, level, iova, dw[at], below ? below->iova : 0, below ? below->size : 0,
                below && below->name ? below->name : "-", above ? above->iova : 0, above && above->name ? above->name : "-");
   };
   auto follow = [&](const char *what, uint32_t at, uint64_t va, uint32_t dwords) {
      struct tu_bo *bo = dwc_find(va, (uint64_t)dwords * 4);
      if (!bo) {
         report(what, at, va, (uint64_t)dwords * 4);
         return;
      }
      if (level < 3 && bo->map && seen.insert(va).second)
         bad += dwc_scan((const uint32_t *)((const char *)bo->map + (va - bo->iova)), dwords, va, level + 1, seen);
   };
   for (uint32_t i = 0; i < count;) {
      const uint32_t header = dw[i];
      uint32_t n;
      if ((header & 0xf0000000) == CP_TYPE4_PKT) {
         n = header & 0x7f;
      } else if ((header & 0xf0000000) == CP_TYPE7_PKT) {
         n = header & 0x3fff;
      } else {
         report("no packet", i, iova + (uint64_t)i * 4, header);   /* the header word stands for the size */
         return bad;   /* nothing below is read as one */
      }
      if (i + 1 + n > count)
         return bad;
      const uint32_t *p = dw + i + 1;
      auto addr = [&](unsigned k) { return (uint64_t)p[k] | ((uint64_t)p[k + 1] << 32); };
      auto check = [&](const char *what, uint64_t va, uint64_t bytes) {
         if (!dwc_find(va, bytes ? bytes : 1))
            report(what, i, va, bytes);
      };
      if ((header & 0xf0000000) == CP_TYPE7_PKT) {
         switch ((header >> 16) & 0x7f) {
         case CP_INDIRECT_BUFFER:
         case CP_INDIRECT_BUFFER_CHAIN:
            if (n >= 3)
               follow("indirect buffer", i, addr(0), p[2] & 0xfffff);
            break;
         case CP_SET_DRAW_STATE:
            for (uint32_t g = 0; g + 2 < n; g += 3) {
               const uint32_t d0 = p[g], dwords = d0 & CP_SET_DRAW_STATE__0_COUNT__MASK;
               if (!dwords || (d0 & (CP_SET_DRAW_STATE__0_DISABLE | CP_SET_DRAW_STATE__0_DISABLE_ALL_GROUPS |
                                     CP_SET_DRAW_STATE__0_LOAD_IMMED)))
                  continue;
               follow("draw state", i, addr(g + 1), dwords);
            }
            break;
         case CP_DRAW_INDX_OFFSET:
            if (n >= 7 && p[6])   /* no index fetch past max_index_count 0 */
               check("index buffer", addr(4), 0);
            break;
         case CP_DRAW_INDIRECT_MULTI:
            if (n == 6) {
               check("indirect arguments", addr(3), 0);
            } else if (n == 8) {
               check("indirect arguments", addr(3), 0);
               check("indirect count", addr(5), 4);
            } else if (n == 9) {
               if (p[5])
                  check("index buffer", addr(3), 0);
               check("indirect arguments", addr(6), 0);
            } else if (n == 11) {
               if (p[5])
                  check("index buffer", addr(3), 0);
               check("indirect arguments", addr(6), 0);
               check("indirect count", addr(8), 4);
            }
            break;
         default:
            break;
         }
      }
      i += 1 + n;
   }
   return bad;
}

/* 'NTNL': first word of a tunnelled call, as served by the driver (NativeAdrenoPublish.cpp). */
#define DW_TUNNEL_MAGIC 0x4e544e4cu

/* One GPU per process: the kernel service has a single connection slot, so the connection and the fence bookkeeping are
 * process state rather than per tu_device state. Every tu_device of the process uses this one connection: a runtime that keeps its
 * device across a GPU recovery (metal2vulkan's device line) makes the next VkDevice while the lost one still lives, and both reach the
 * same kernel client, its GPU window and its objects. users counts the devices; the last one to finish closes the connection. */
static struct {
   io_connect_t conn;
   bool open;
   unsigned users;   /* tu_devices using the connection (darwin_device_init/finish), under darwin_conn_lock */
   pthread_mutex_t lock;
   /* Fences of the submissions still possibly in flight, oldest first (the kernel keeps at most eight jobs). */
   uint32_t inflight[8];
   unsigned inflight_count;
   struct tu_queue **queues;
   unsigned queue_count;
   unsigned queue_capacity;
   bool tunnel;
   uint32_t selector;
   uint32_t last_fence;
   uint64_t submitted;
   const NativeAdrenoAbiFencePage *fence_page;
   mach_vm_address_t fence_page_addr;
   uint32_t fence_epoch;
   NativeAdrenoAbiDeviceInfo info;
   NativeAdrenoAbiParams params;
} dw = { .lock = PTHREAD_MUTEX_INITIALIZER };

/* Preserve the native handle, CPU view and IOVA until the captured ring fence
 * actually completed. An unrelated later submission never extends this lease.
 * The queue grows with what is waiting; destruction never waits. */
struct darwin_retired_bo {
   uint64_t handle, iova, size;
   void *mapping;
   uint32_t token, fence;
   bool cacheable, read_only;
};

/* A freed BO whose fence completed stays whole (kernel handle, GPU mapping, CPU lease) in a size-class cache and is handed to the next
 * allocation of its class: one BoAlloc + BoMap (the SMMU table update, about a millisecond) and one BoFree + unmap saved per reuse.
 * Classes are the size rounded up to a quarter of its power of two (4 KiB steps up to 16 KiB). Replayable BOs (client addresses) and
 * host imports never enter it. */
/* No byte or entry limit: as Metal's own resource cache does, the cache gives everything back when the system reports memory pressure
 * (DISPATCH_SOURCE_TYPE_MEMORYPRESSURE, warning or critical, the signal Apple's frameworks purge on) and when an allocation or a GPU range
 * cannot be had (then the allocation is tried again). */
static volatile uint32_t darwin_memory_pressure;   /* bumped by the memory-pressure source; each device flushes once per change */
/* UniXNU-piano (0009, 2026-11-12): every BO piano's kernel gives is wired memory of the system, and the first desktop sessions ran out of
 * it (desk-dev: XNU had no pages to wire, WindowServer's BoAllocs failed and SkyLight aborted). Not one of the nineteen GPU processes was
 * under the memory pressure the frameworks purge on (memory_pressure: 22 % free): what they held stayed. So a cached BO no allocation
 * took within TU_DARWIN_BO_CACHE_AGE_MS (2000 by default; 0: kept, as before) goes back to the kernel, by a one-shot timer armed only
 * while something is cached or waits for its fence (an idle process with nothing cached is never woken), and so do freed BOs whose
 * fence passed while the process did nothing else. When a BoAlloc finds no memory even after this process's cache went back, every
 * GPU process is asked to give its cache back now (the Darwin notification below, posted at most every 50 ms) and the allocation is
 * tried again a few times over about 120 ms. */
#define DARWIN_RECLAIM_NOTIFICATION "org.erhai.sm8750.gpu-reclaim"
struct darwin_cached_bo {
   uint64_t handle, iova, size, stamp;
   void *mapping;
   uint32_t token;
   bool read_only;
   uint64_t cached_ns;   /* os_time_get_nano() when it was cached (0009) */
};
struct darwin_bo_cache_stats {
   uint64_t lookups, hits, inserts, evictions, flushes, bytes_peak;
   uint64_t small_lookups, small_hits, small_evictions;   /* of BOs in the small budget (darwin_small) */
   uint64_t aged, trims, reclaims_asked, reclaims_seen, retries, retry_wins;   /* 0009: the idle trim and the reclaim */
};

/* The GPU address space as two red-black trees over the free holes (Mesa's rb_tree, the same algorithm as XNU's libkern/tree.h): by
 * address, to find a hole's neighbours when a range is freed and merge them, and by (size, address), to find the smallest hole that
 * fits an allocation. Allocation, free and merge are all O(log n) in the number of holes; the heap it replaces (a list of holes) was
 * walked from its head on every free and every allocation. */
struct darwin_va_hole {
   struct rb_node by_address, by_size;
   uint64_t start, size;
};
struct darwin_va {
   struct rb_tree address, size;
   bool seeded;
   uint64_t holes, allocs, frees, merges;
   uint64_t used;   /* bytes handed out */
};
/* The connection's GPU window as free ranges. The kernel keeps one GPU address space per connection and refuses a map over a live one,
 * so every device on the connection takes its addresses from this one set: a device of its own that started from the whole window
 * again handed out the addresses the earlier device's live BOs still held (BoMap: overlaps the mapping at the window's start). Seeded at
 * the connection's first allocation; emptied when the connection closes, which takes every mapping with it. */
static pthread_mutex_t darwin_conn_lock = PTHREAD_MUTEX_INITIALIZER;   /* dw.open, dw.conn and dw.users across open and close */
static pthread_mutex_t darwin_va_lock = PTHREAD_MUTEX_INITIALIZER;
static struct darwin_va darwin_conn_va;

struct darwin_retire_state {
   pthread_mutex_t lock;
   struct darwin_retired_bo *entries;   /* a ring of `capacity` records, grown when full */
   unsigned capacity, head, count;
   VkResult failure;
   uint64_t enqueued, reaped, pressure_waits;
   struct darwin_cached_bo *cache;
   unsigned cache_count, cache_capacity;
   uint64_t cache_bytes, cache_stamp;
   uint64_t small_bytes;   /* of cache_bytes, those of BOs in the small budget */
   uint32_t pressure_seen;
   struct darwin_bo_cache_stats cache_stats;
   /* 0009: the idle trim's one-shot timer (on a serial queue of its own; armed under `lock`) and its device. */
   dispatch_queue_t trim_queue;
   dispatch_source_t trim_timer;
   bool trim_armed;
   uint64_t last_alloc_ns;   /* os_time_get_nano() of the last cache lookup: small BOs stay warm while active */
   struct tu_device *dev;
   /* Timeline WAIT_ANY support (protected by dev->submit_mutex): avoids Mesa's busy-spin fallback
    * when waiting on GPU timeline fences alongside host-signaled wake semaphores. */
   uint64_t timeline_seq;
   bool fence_watcher_started;
   bool fence_watcher_stop;
   bool fence_watcher_has_done;
   uint64_t fence_watcher_aged_seq;
   VkResult fence_watcher_error;
   uint32_t fence_watcher_target;
   uint32_t fence_watcher_done;
   pthread_t fence_watcher_thread;
   pthread_cond_t fence_watcher_cond;
   struct tu_device *fence_watcher_dev;
};
static struct darwin_retire_state *darwin_stats_state;   /* for tu_darwin_bo_cache_stats */

extern "C" __attribute__((visibility("default"))) void tu_darwin_bo_cache_stats(uint64_t out[8]);
extern "C" __attribute__((visibility("default"))) void
tu_darwin_bo_cache_stats(uint64_t out[8])
{
   struct darwin_retire_state *retire = darwin_stats_state;
   memset(out, 0, 8 * sizeof(uint64_t));
   if (!retire)
      return;
   pthread_mutex_lock(&retire->lock);
   out[0] = retire->cache_stats.lookups;
   out[1] = retire->cache_stats.hits;
   out[2] = retire->cache_stats.inserts;
   out[3] = retire->cache_stats.evictions;
   out[4] = retire->cache_stats.flushes;
   out[5] = retire->cache_bytes;
   out[6] = retire->cache_stats.bytes_peak;
   out[7] = p_atomic_read(&darwin_conn_va.holes);
   pthread_mutex_unlock(&retire->lock);
}

static const char *
dw_method_name(uint32_t method)
{
   switch (method) {
   case NativeAdrenoMethodQuery: return "Query";
   case NativeAdrenoMethodBoAlloc: return "BoAlloc";
   case NativeAdrenoMethodBoMap: return "BoMap";
   case NativeAdrenoMethodBoFree: return "BoFree";
   case NativeAdrenoMethodSubmit: return "Submit";
   case NativeAdrenoMethodWaitFence: return "WaitFence";
   case NativeAdrenoMethodGetTimestamp: return "GetTimestamp";
   case NativeAdrenoMethodGetStatus: return "GetStatus";
   case NativeAdrenoMethodSetMetadata: return "SetMetadata";
   case NativeAdrenoMethodGetMetadata: return "GetMetadata";
   case NativeAdrenoMethodCreateQueue: return "CreateQueue";
   case NativeAdrenoMethodCloseQueue: return "CloseQueue";
   case NativeAdrenoMethodBoCpuMap: return "BoCpuMap";
   case NativeAdrenoMethodBoCpuUnmap: return "BoCpuUnmap";
   case NativeAdrenoMethodGetDeviceInfo: return "GetDeviceInfo";
   case NativeAdrenoMethodBoImport: return "BoImport";
   default: return NULL;
   }
}

/* The first failure of each kernel method and status in this process on stderr, then its 10th, 100th, ... (a call that keeps failing
 * stays visible without a line per call), where a Metal client's line reaches the kernel console (stderr-log=1): the release build's
 * vk_log says nothing, and a refused allocation is otherwise only an out-of-memory answer to the runtime. The answers the backend
 * expects are left out: a fence wait's slice that timed out, a full ring or a BO still busy (both retried), no status counters. */
static void
dw_note_failure(uint32_t method, kern_return_t kr)
{
   if ((method == NativeAdrenoMethodWaitFence && kr == kIOReturnTimeout) ||
       ((method == NativeAdrenoMethodSubmit || method == NativeAdrenoMethodBoFree) && kr == kIOReturnBusy) ||
       (method == NativeAdrenoMethodGetStatus && kr == kIOReturnUnsupported))
      return;
   static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
   static struct { uint32_t method; kern_return_t kr; uint64_t count; } seen[32];
   static uint64_t others;
   uint64_t count;
   pthread_mutex_lock(&lock);
   unsigned i = 0;
   while (i < 32 && seen[i].count && (seen[i].method != method || seen[i].kr != kr))
      i++;
   if (i < 32) {
      seen[i].method = method;
      seen[i].kr = kr;
      count = ++seen[i].count;
   } else {
      count = ++others;
   }
   pthread_mutex_unlock(&lock);
   uint64_t mark = 1;
   while (mark < count)
      mark *= 10;
   if (mark != count)
      return;
   const char *name = dw_method_name(method);
   if (name)
      mesa_loge("NativeAdreno: kernel %s failed: 0x%x (%llu time%s)", name, kr, (unsigned long long)count, count == 1 ? "" : "s");
   else
      mesa_loge("NativeAdreno: kernel method %u failed: 0x%x (%llu time%s)", method, kr, (unsigned long long)count,
                count == 1 ? "" : "s");
}

static kern_return_t
dw_call_native(uint32_t method, const void *in, size_t in_size, void *out,
               size_t out_size)
{
   size_t out_bytes = out_size;
   uint32_t selector = method;
   uint8_t request[8 + sizeof(NativeAdrenoAbiSubmit)];
   if (dw.tunnel) {
      if (in_size > sizeof(NativeAdrenoAbiSubmit))
         return kIOReturnBadArgument;
      const uint32_t header[] = {DW_TUNNEL_MAGIC, method};
      memcpy(request, header, sizeof(header));
      if (in_size)
         memcpy(request + sizeof(header), in, in_size);
      selector = dw.selector;
      in = request;
      in_size += sizeof(header);
   }
   kern_return_t kr = IOConnectCallStructMethod(dw.conn, selector, in, in_size, out_size ? out : NULL,
                                                out_size ? &out_bytes : NULL);
   if (kr == KERN_SUCCESS && out_size && out_bytes != out_size)
      return kIOReturnIOError;
   return kr;
}

static kern_return_t
dw_call(uint32_t method, const void *in, size_t in_size, void *out,
        size_t out_size)
{
   const kern_return_t kr = dw_call_native(method, in, in_size, out, out_size);
   if (kr != KERN_SUCCESS)
      dw_note_failure(method, kr);
   return kr;
}

static bool
dw_probe_selector(void)
{
   const uint32_t header[2] = {DW_TUNNEL_MAGIC, 0xffffffffu};
   for (uint32_t s = 0; s < 256; s++) {
      if (IOConnectCallStructMethod(dw.conn, s, header, sizeof(header), NULL, NULL) == KERN_SUCCESS) {
         dw.selector = s;
         return true;
      }
   }
   return false;
}

static VkResult
dw_open_connection(struct tu_instance *instance)
{
   /* TU_DARWIN_SERVICE names the IOKit service (default: the AGX accelerator the original Metal discovery finds), TU_DARWIN_OPEN_TYPE its open
    * type (default 0x4147, the type the driver serves to the plugin). NativeAdrenoGpuPublished with type 0 is the unsandboxed direct form. */
   const char *service_name = getenv("TU_DARWIN_SERVICE");
   if (!service_name || !*service_name)
      service_name = "IOAcceleratorES";
   const char *type_text = getenv("TU_DARWIN_OPEN_TYPE");
   uint32_t open_type = type_text && *type_text ? (uint32_t)strtoul(type_text, NULL, 0) : 0x4147u;
   const bool direct = !strcmp(service_name, "NativeAdrenoGpuPublished");
   if (direct && !(type_text && *type_text))
      open_type = 0;
   io_service_t service = IOServiceGetMatchingService(
      kIOMainPortDefault, IOServiceMatching(service_name));
   if (!service)
      return VK_ERROR_INCOMPATIBLE_DRIVER;

   kern_return_t kr = IOServiceOpen(service, mach_task_self(), open_type, &dw.conn);
   IOObjectRelease(service);
   if (kr != KERN_SUCCESS) {
      return vk_startup_errorf(instance, VK_ERROR_INITIALIZATION_FAILED,
                               "IOServiceOpen(%s, 0x%x) failed: 0x%x", service_name, open_type, kr);
   }
   dw.tunnel = !direct;
   if (dw.tunnel && !dw_probe_selector()) {
      IOServiceClose(dw.conn);
      dw.conn = 0;
      return vk_startup_errorf(instance, VK_ERROR_INITIALIZATION_FAILED, "no external-method selector is admitted for this process");
   }

   kr = dw_call(NativeAdrenoMethodQuery, NULL, 0, &dw.params, sizeof(dw.params));
   if (kr == KERN_SUCCESS && dw.params.abi_version != NativeAdrenoAbiVersion)
      kr = kIOReturnUnsupported;
   if (kr == KERN_SUCCESS)
      kr = dw_call(NativeAdrenoMethodGetDeviceInfo, NULL, 0, &dw.info, sizeof(dw.info));
   if (kr != KERN_SUCCESS) {
      IOServiceClose(dw.conn);
      dw.conn = 0;
      return vk_startup_errorf(instance, VK_ERROR_INITIALIZATION_FAILED,
                               "NativeAdreno query failed: 0x%x", kr);
   }
   dw.open = true;
   dw.inflight_count = 0;
   p_atomic_set(&dw.last_fence, 0u);
   p_atomic_set(&dw.submitted, 0ull);
   dw.fence_page = NULL;
   dw.fence_page_addr = 0;
   __atomic_store_n(&dw.fence_epoch, 0u, __ATOMIC_RELAXED);
   {
      /* Best-effort read-only mapping of the kernel's retired-fence page: older kernels refuse
       * NativeAdrenoFencePageType (or report an older version) and Turnip falls back to WaitFence. */
      mach_vm_address_t faddr = 0;
      mach_vm_size_t flen = 0;
      kern_return_t fkr = IOConnectMapMemory64(
         dw.conn, NativeAdrenoFencePageType, mach_task_self(), &faddr, &flen,
         kIOMapAnywhere | kIOMapReadOnly);
      if (fkr == KERN_SUCCESS && faddr && flen >= sizeof(NativeAdrenoAbiFencePage)) {
         const NativeAdrenoAbiFencePage *fp =
            (const NativeAdrenoAbiFencePage *)(uintptr_t)faddr;
         if (__atomic_load_n(&fp->magic, __ATOMIC_ACQUIRE) == NativeAdrenoFencePageMagic &&
             __atomic_load_n(&fp->version, __ATOMIC_ACQUIRE) == NativeAdrenoFencePageVersion) {
            dw.fence_page = fp;
            dw.fence_page_addr = faddr;
            const uint32_t ep1 = __atomic_load_n(&fp->epoch, __ATOMIC_ACQUIRE);
            const uint32_t fl1 = __atomic_load_n(&fp->flags, __ATOMIC_ACQUIRE);
            const uint32_t ep2 = __atomic_load_n(&fp->epoch, __ATOMIC_ACQUIRE);
            if (fl1 == 0 && ep1 != 0 && ep1 == ep2)
               __atomic_store_n(&dw.fence_epoch, ep1, __ATOMIC_RELEASE);
         } else {
            IOConnectUnmapMemory64(dw.conn, NativeAdrenoFencePageType, mach_task_self(), faddr);
         }
      }
   }
   return VK_SUCCESS;
}

static void darwin_va_del(struct darwin_va *va, struct darwin_va_hole *hole);

/* Called under darwin_conn_lock. Closing makes the kernel drain the GPU and free every object of the connection, its mappings too:
 * the window is all free again for the next connection. */
static void
dw_close_connection(void)
{
   if (dw.open) {
      if (dw.fence_page_addr) {
         IOConnectUnmapMemory64(dw.conn, NativeAdrenoFencePageType, mach_task_self(), dw.fence_page_addr);
         dw.fence_page = NULL;
         dw.fence_page_addr = 0;
         __atomic_store_n(&dw.fence_epoch, 0u, __ATOMIC_RELAXED);
      }
      IOServiceClose(dw.conn);
      dw.conn = 0;
      dw.open = false;
      pthread_mutex_lock(&dw.lock);
      dw.inflight_count = 0;
      free(dw.queues);
      dw.queues = NULL;
      dw.queue_count = 0;
      dw.queue_capacity = 0;
      p_atomic_set(&dw.last_fence, 0u);
      p_atomic_set(&dw.submitted, 0ull);
      pthread_mutex_unlock(&dw.lock);
      pthread_mutex_lock(&darwin_va_lock);
      struct rb_node *node;
      while ((node = rb_tree_first(&darwin_conn_va.address)))
         darwin_va_del(&darwin_conn_va, rb_node_data(struct darwin_va_hole, node, by_address));
      darwin_conn_va = {};
      pthread_mutex_unlock(&darwin_va_lock);
   }
}

/* A device takes the process's connection, opening it when no device holds it (the enumeration probe closed its own). */
static VkResult
dw_take_connection(struct tu_instance *instance)
{
   pthread_mutex_lock(&darwin_conn_lock);
   VkResult result = dw.open ? VK_SUCCESS : dw_open_connection(instance);
   if (result == VK_SUCCESS)
      ++dw.users;
   pthread_mutex_unlock(&darwin_conn_lock);
   return result;
}

/* A device lets go of the connection; the last one closes it. */
static void
dw_put_connection(void)
{
   pthread_mutex_lock(&darwin_conn_lock);
   assert(dw.users);
   if (dw.users && !--dw.users)
      dw_close_connection();
   pthread_mutex_unlock(&darwin_conn_lock);
}

/* The enumeration probe's close: never under a device that uses the connection. */
static void
dw_close_unused_connection(void)
{
   pthread_mutex_lock(&darwin_conn_lock);
   if (!dw.users)
      dw_close_connection();
   pthread_mutex_unlock(&darwin_conn_lock);
}

static bool
dw_connection_failed(kern_return_t kr)
{
   return kr == kIOReturnNotResponding || kr == kIOReturnNoDevice ||
          kr == kIOReturnIOError || kr == kIOReturnNotReady;
}

static VkResult
dw_status_to_vk(struct tu_device *dev, kern_return_t kr, const char *what)
{
   if (kr == KERN_SUCCESS)
      return VK_SUCCESS;
   if (kr == kIOReturnTimeout)
      return VK_TIMEOUT;
   return vk_device_set_lost(&dev->vk, "%s failed: 0x%x", what, kr);
}

static VkResult darwin_device_check_status(struct tu_device *device);

static inline bool
darwin_fence_within_quarter_ring(uint32_t a, uint32_t b)
{
   uint32_t d = a - b;
   return d < 0x40000000u || d > 0xc0000000u;
}

/* Clears matching or completed 32-bit ring watermarks across live registered submitqueues without
 * wiping concurrent submissions that just crossed 2^31. */
static void
dw_clear_retired_watermarks(uint32_t fence, bool aged_out)
{
   if (!fence)
      return;
   pthread_mutex_lock(&dw.lock);
   uint32_t last = p_atomic_read(&dw.last_fence);
   if (last == fence)
      p_atomic_cmpxchg(&dw.last_fence, last, 0u);
   unsigned kept = 0;
   for (unsigned i = 0; i < dw.inflight_count; ++i) {
      uint32_t inf = dw.inflight[i];
      bool retired = (inf == fence) ||
                     (!aged_out && (uint32_t)(fence - inf) < 0x40000000u);
      if (!retired)
         dw.inflight[kept++] = inf;
   }
   dw.inflight_count = kept;
   for (unsigned i = 0; i < dw.queue_count; ++i) {
      struct tu_queue *q = dw.queues[i];
      uint32_t qf_val = (uint32_t)p_atomic_read(&q->fence);
      if (qf_val && (qf_val == fence ||
                     (!aged_out && (uint32_t)(fence - qf_val) < 0x40000000u)))
         p_atomic_cmpxchg(&q->fence, (int)qf_val, 0);
   }
   pthread_mutex_unlock(&dw.lock);
}

/* Advance this connection's verified epoch after a kernel WaitFence confirms the context is alive. */
static inline void
dw_fence_sync_epoch(uint32_t epoch)
{
   if (!epoch)
      return;
   uint32_t cur = __atomic_load_n(&dw.fence_epoch, __ATOMIC_RELAXED);
   while ((cur == 0u || (int32_t)(epoch - cur) > 0) &&
          !__atomic_compare_exchange_n(&dw.fence_epoch, &cur, epoch, true,
                                        __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {}
}

/* Lockless check against the kernel's read-only retired-fence page:
 * returns 1 if `fence` has retired within the safe quarter-ring window, 0 if still pending within
 * a quarter-ring ahead of `retired`, or -1 to fall back to kernel WaitFence (unmapped / older
 * kernel / invalid fence 0 / no submissions yet / retired == 0 / lost, polling, or recovering /
 * epoch changed / outside quarter-ring where 2^31 fence aging may apply). */
static inline int
dw_fence_poll_memstore(uint32_t fence)
{
   const NativeAdrenoAbiFencePage *fp = dw.fence_page;
   if (!fp || !fence || !p_atomic_read(&dw.submitted))
      return -1;
   const uint32_t known_epoch = __atomic_load_n(&dw.fence_epoch, __ATOMIC_ACQUIRE);
   if (!known_epoch)
      return -1;
   const uint32_t epoch1 = __atomic_load_n(&fp->epoch, __ATOMIC_ACQUIRE);
   if (epoch1 != known_epoch)
      return -1;
   if (__atomic_load_n(&fp->flags, __ATOMIC_ACQUIRE) != 0)
      return -1;
   const uint32_t retired = __atomic_load_n(&fp->retired, __ATOMIC_ACQUIRE);
   const uint32_t flags2 = __atomic_load_n(&fp->flags, __ATOMIC_ACQUIRE);
   const uint32_t epoch2 = __atomic_load_n(&fp->epoch, __ATOMIC_ACQUIRE);
   if (flags2 != 0 || epoch2 != epoch1 || !retired)
      return -1;
   if (!darwin_fence_within_quarter_ring(retired, fence))
      return -1;
   return (int32_t)(retired - fence) >= 0 ? 1 : 0;
}

/* Waits for a fence in short kernel waits so the connection lock is never held for long. */
static VkResult
dw_wait_fence_raw(struct tu_device *dev, uint32_t fence, uint64_t abs_timeout_ns,
                  bool *aged_out = NULL)
{
   if (aged_out)
      *aged_out = false;
   if (!fence)
      return VK_SUCCESS;
   if (vk_device_is_lost(&dev->vk))
      return VK_ERROR_DEVICE_LOST;
   const int fast = dw_fence_poll_memstore(fence);
   if (fast == 1) {
      dw_clear_retired_watermarks(fence, false);
      return VK_SUCCESS;
   }
   if (fast == 0 && abs_timeout_ns == 0)
      return VK_TIMEOUT;
   for (;;) {
      uint32_t pre_epoch = 0;
      bool can_sync_epoch = false;
      const NativeAdrenoAbiFencePage *fp = dw.fence_page;
      if (fp) {
         pre_epoch = __atomic_load_n(&fp->epoch, __ATOMIC_ACQUIRE);
         can_sync_epoch = (__atomic_load_n(&fp->flags, __ATOMIC_ACQUIRE) == 0);
      }
      uint64_t now = os_time_get_nano();
      /* The rest of the wait, at most 100 ms a call: the kernel sleeps between fence interrupts until the fence or the
       * timeout. One 1 ms slice a call made a frame's wait several IOKit calls (i553: 258682 waits in 166 s, 97 % timed out). */
      uint64_t slice = 100000000; /* 100 ms */
      if (abs_timeout_ns != UINT64_MAX)
         slice = abs_timeout_ns > now ? MIN2(abs_timeout_ns - now, slice) : 0;
      NativeAdrenoAbiWaitFence req = {.fence = fence, .timeout_ns = slice};
      kern_return_t kr = dw_call_native(NativeAdrenoMethodWaitFence, &req, sizeof(req), NULL, 0);
      if (kr == KERN_SUCCESS) {
         if (can_sync_epoch && pre_epoch)
            dw_fence_sync_epoch(pre_epoch);
         dw_clear_retired_watermarks(fence, false);
         return VK_SUCCESS;
      }
      if (kr == kIOReturnBadArgument && p_atomic_read(&dw.submitted) > 0) {
         /* A previously issued 32-bit ring fence that slid past the kernel's 2^31 issuedFence() half-range while this
          * process was idle retired >2^31 submissions ago; verify the connection has not faulted or closed first. */
         VkResult status = darwin_device_check_status(dev);
         if (status != VK_SUCCESS)
            return status;
         if (aged_out)
            *aged_out = true;
         dw_clear_retired_watermarks(fence, true);
         return VK_SUCCESS;
      }
      if (kr != kIOReturnTimeout) {
         dw_note_failure(NativeAdrenoMethodWaitFence, kr);
         return dw_status_to_vk(dev, kr, "wait fence");
      }
      if (slice == 0)
         return VK_TIMEOUT;
      if (abs_timeout_ns != UINT64_MAX && os_time_get_nano() >= abs_timeout_ns)
         return VK_TIMEOUT;
   }
}

static VkResult darwin_collect_retired(struct tu_device *dev);

static VkResult
dw_wait_fence_locked_free(struct tu_device *dev, uint32_t fence, uint64_t abs_timeout_ns,
                          bool *aged_out = NULL)
{
   VkResult result = dw_wait_fence_raw(dev, fence, abs_timeout_ns, aged_out);
   /* Fence observation is also a retirement opportunity, so a quiet application
    * need not allocate another BO to release completed deferred storage. */
   return result == VK_SUCCESS ? darwin_collect_retired(dev) : result;
}

static VkResult
darwin_queue_wait_fence(struct tu_queue *queue, uint32_t fence, uint64_t timeout_ns)
{
   if (!fence)
      return VK_SUCCESS;
   const uint64_t now = os_time_get_nano();
   const uint64_t abs = timeout_ns > UINT64_MAX - now ? UINT64_MAX : now + timeout_ns;
   VkResult result = dw_wait_fence_locked_free(queue->device, fence, abs);
   if (result == VK_SUCCESS)
      p_atomic_cmpxchg(&queue->fence, (int)fence, 0);
   return result;
}

static int
darwin_submitqueue_new(struct tu_device *dev, struct tu_queue *queue)
{
   (void)dev;
   /* The kernel client has queue 0 from open(); every submission rides the one shared ring. Through the virtio GPU that ring is
    * at the host's default priority, and a queue made with a higher global priority raises it for the process. */
   queue->msm_queue_id = 0;
   p_atomic_set(&queue->fence, 0);
   pthread_mutex_lock(&dw.lock);
   for (unsigned i = 0; i < dw.queue_count; ++i) {
      if (dw.queues[i] == queue) {
         pthread_mutex_unlock(&dw.lock);
         return 0;
      }
   }
   if (dw.queue_count == dw.queue_capacity) {
      unsigned next_cap = dw.queue_capacity ? dw.queue_capacity * 2 : 8;
      struct tu_queue **grown =
         (struct tu_queue **)realloc(dw.queues, next_cap * sizeof(*grown));
      if (!grown) {
         pthread_mutex_unlock(&dw.lock);
         return -ENOMEM;
      }
      dw.queues = grown;
      dw.queue_capacity = next_cap;
   }
   dw.queues[dw.queue_count++] = queue;
   pthread_mutex_unlock(&dw.lock);
   return 0;
}

static void
darwin_submitqueue_close(struct tu_device *dev, struct tu_queue *queue)
{
   (void)dev;
   pthread_mutex_lock(&dw.lock);
   for (unsigned i = 0; i < dw.queue_count; ++i) {
      if (dw.queues[i] == queue) {
         dw.queues[i] = dw.queues[--dw.queue_count];
         break;
      }
   }
   pthread_mutex_unlock(&dw.lock);
}

/* ---- GPU address space: the client picks addresses out of [va_start, va_start + va_size). ---- */

static int
darwin_va_cmp_address(const struct rb_node *a, const struct rb_node *b)
{
   const struct darwin_va_hole *x = rb_node_data(struct darwin_va_hole, a, by_address);
   const struct darwin_va_hole *y = rb_node_data(struct darwin_va_hole, b, by_address);
   return x->start > y->start ? -1 : x->start < y->start ? 1 : 0;
}

static int
darwin_va_cmp_size(const struct rb_node *a, const struct rb_node *b)
{
   const struct darwin_va_hole *x = rb_node_data(struct darwin_va_hole, a, by_size);
   const struct darwin_va_hole *y = rb_node_data(struct darwin_va_hole, b, by_size);
   if (x->size != y->size)
      return x->size > y->size ? -1 : 1;
   return x->start > y->start ? -1 : x->start < y->start ? 1 : 0;
}

/* rb_tree_insert puts a node on the left when cmp(existing, new) < 0, so the comparators above answer the opposite of the natural order:
 * the left subtree holds the smaller keys, first/next walk upwards, and both lookups below descend by hand. */
static struct darwin_va_hole *
darwin_va_smallest_fit(struct darwin_va *va, uint64_t size)
{
   struct rb_node *best = NULL;
   for (struct rb_node *x = va->size.root; x;) {
      if (rb_node_data(struct darwin_va_hole, x, by_size)->size >= size) {
         best = x;
         x = x->left;
      } else {
         x = x->right;
      }
   }
   return best ? rb_node_data(struct darwin_va_hole, best, by_size) : NULL;
}

/* The hole with the largest start at or below the address. */
static struct darwin_va_hole *
darwin_va_hole_at_or_below(struct darwin_va *va, uint64_t address)
{
   struct rb_node *best = NULL;
   for (struct rb_node *x = va->address.root; x;) {
      if (rb_node_data(struct darwin_va_hole, x, by_address)->start <= address) {
         best = x;
         x = x->right;
      } else {
         x = x->left;
      }
   }
   return best ? rb_node_data(struct darwin_va_hole, best, by_address) : NULL;
}

static bool
darwin_va_add(struct darwin_va *va, uint64_t start, uint64_t size)
{
   if (!size)
      return true;
   struct darwin_va_hole *hole = (struct darwin_va_hole *)calloc(1, sizeof(*hole));
   if (!hole)
      return false;   /* the range is lost, not reused: never handed out twice */
   hole->start = start;
   hole->size = size;
   rb_tree_insert(&va->address, &hole->by_address, darwin_va_cmp_address);
   rb_tree_insert(&va->size, &hole->by_size, darwin_va_cmp_size);
   ++va->holes;
   return true;
}

static void
darwin_va_del(struct darwin_va *va, struct darwin_va_hole *hole)
{
   rb_tree_remove(&va->address, &hole->by_address);
   rb_tree_remove(&va->size, &hole->by_size);
   --va->holes;
   free(hole);
}

/* Takes [at, at + size) out of a hole that contains it; what is left on either side stays free. */
static void
darwin_va_carve(struct darwin_va *va, struct darwin_va_hole *hole, uint64_t at, uint64_t size)
{
   const uint64_t begin = hole->start, end = hole->start + hole->size;
   darwin_va_del(va, hole);
   darwin_va_add(va, begin, at - begin);
   darwin_va_add(va, at + size, end - (at + size));
   ++va->allocs;
   va->used += size;
}

/* From the smallest hole that fits (best fit); a high allocation takes the end of it. 0 when nothing fits. */
static uint64_t
darwin_va_alloc(struct darwin_va *va, uint64_t size, uint64_t alignment, bool high)
{
   if (!size || !alignment || (alignment & (alignment - 1)))
      return 0;
   struct darwin_va_hole *hole = darwin_va_smallest_fit(va, size);
   while (hole) {
      const uint64_t end = hole->start + hole->size;
      uint64_t at;
      bool fits;
      if (high) {
         at = (end - size) & ~(alignment - 1);
         fits = at >= hole->start;
      } else {
         at = (hole->start + alignment - 1) & ~(alignment - 1);
         fits = at >= hole->start && at <= end && end - at >= size;
      }
      if (fits) {
         darwin_va_carve(va, hole, at, size);
         return at;
      }
      struct rb_node *next = rb_node_next(&hole->by_size);
      hole = next ? rb_node_data(struct darwin_va_hole, next, by_size) : NULL;
   }
   return 0;
}

/* The range at a client-chosen address, when it is all free. */
static bool
darwin_va_alloc_at(struct darwin_va *va, uint64_t address, uint64_t size)
{
   struct darwin_va_hole *hole = darwin_va_hole_at_or_below(va, address);
   if (!size || !hole || address - hole->start >= hole->size || hole->start + hole->size - address < size)
      return false;
   darwin_va_carve(va, hole, address, size);
   return true;
}

/* Returns a range and merges it with the free holes that touch it. A range that overlaps a free hole is a double free: refused. */
static void
darwin_va_free(struct darwin_va *va, uint64_t address, uint64_t size)
{
   if (!size)
      return;
   struct darwin_va_hole *below = darwin_va_hole_at_or_below(va, address);
   struct rb_node *after = below ? rb_node_next(&below->by_address) : rb_tree_first(&va->address);
   struct darwin_va_hole *above = after ? rb_node_data(struct darwin_va_hole, after, by_address) : NULL;
   if ((below && below->start + below->size > address) || (above && above->start < address + size)) {
      mesa_loge("darwin: GPU range %#llx+%#llx freed over a free hole", (unsigned long long)address,
                (unsigned long long)size);
      return;
   }
   uint64_t begin = address, end = address + size;
   if (below && below->start + below->size == address) {
      begin = below->start;
      darwin_va_del(va, below);
      ++va->merges;
   }
   if (above && above->start == end) {
      end = above->start + above->size;
      darwin_va_del(va, above);
      ++va->merges;
   }
   darwin_va_add(va, begin, end - begin);
   ++va->frees;
   va->used -= size;
}

static VkResult
darwin_allocate_iova(struct tu_device *dev, uint64_t size, uint64_t client_iova,
                     enum tu_bo_alloc_flags flags, uint64_t *iova)
{
   struct darwin_va *va = &darwin_conn_va;
   *iova = 0;
   pthread_mutex_lock(&darwin_va_lock);
   if (!va->seeded) {
      /* The connection's first allocation: nothing is mapped in its window yet (dw_close_connection emptied the set). */
      va->seeded = true;
      darwin_va_add(va, dev->physical_device->va_start, dev->physical_device->va_size);
   }
   if (flags & TU_BO_ALLOC_REPLAYABLE) {
      if (client_iova) {
         if (darwin_va_alloc_at(va, client_iova, size))
            *iova = client_iova;
         else {
            pthread_mutex_unlock(&darwin_va_lock);
            return VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS;
         }
      } else {
         *iova = darwin_va_alloc(va, size, os_page_size, true);
      }
   } else {
      *iova = darwin_va_alloc(va, size, os_page_size, false);
   }
   /* An address range is what this device runs out of without the kernel refusing anything (the virtio GPU gives each context a
    * slice of the host GPU's address space, 2 GiB): say so, with what the range holds, so a lost device is traced to it. */
   const uint64_t used = va->used, holes = va->holes;
   pthread_mutex_unlock(&darwin_va_lock);
   /* The first of these and then every 10th, 100th, ... (a full window refuses every allocation after it). */
   static uint64_t refusals;
   const uint64_t refused = *iova ? 0 : p_atomic_inc_return(&refusals);
   uint64_t mark = 1;
   while (refused && mark < refused)
      mark *= 10;
   if (refused && mark == refused)
      mesa_loge("darwin: no GPU address range of %llu bytes: %llu of %llu bytes in use, %llu holes (%llu refusal%s)", (unsigned long long)size,
                (unsigned long long)used, (unsigned long long)dev->physical_device->va_size, (unsigned long long)holes,
                (unsigned long long)refused, refused == 1 ? "" : "s");
   return *iova ? VK_SUCCESS : VK_ERROR_OUT_OF_DEVICE_MEMORY;
}

static void
darwin_free_iova(struct tu_device *dev, uint64_t iova, uint64_t size)
{
   pthread_mutex_lock(&darwin_va_lock);
   darwin_va_free(&darwin_conn_va, iova, size);
   pthread_mutex_unlock(&darwin_va_lock);
}

/* Hands the CPU lease, the kernel allocation and the GPU range of a BO back. VK_NOT_READY: the kernel still holds it (retry later);
 * anything else is final (an unexpected kernel status loses the device). Safe to call without retire->lock. */
static VkResult
darwin_release_native(struct tu_device *dev, uint64_t handle, uint64_t iova,
                      uint64_t size, void **mapping, uint32_t *token)
{
   if (*token) {
      if (*mapping) {
         kern_return_t kr = IOConnectUnmapMemory64(dw.conn, *token, mach_task_self(), (mach_vm_address_t)(uintptr_t)*mapping);
         if (kr != KERN_SUCCESS)
            return vk_device_set_lost(&dev->vk, "deferred CPU unmap failed: 0x%x", kr);
         *mapping = NULL;
      }
      NativeAdrenoAbiBoCpuUnmap undo = {.handle = handle, .token = *token};
      kern_return_t kr = dw_call(NativeAdrenoMethodBoCpuUnmap, &undo, sizeof(undo), NULL, 0);
      if (kr != KERN_SUCCESS)
         return vk_device_set_lost(&dev->vk, "deferred CPU lease release failed: 0x%x", kr);
      *token = 0;
   }
   NativeAdrenoAbiBoFree release = {.handle = handle};
   kern_return_t kr = dw_call(NativeAdrenoMethodBoFree, &release, sizeof(release), NULL, 0);
   if (kr == kIOReturnBusy)
      return VK_NOT_READY;
   if (kr != KERN_SUCCESS)
      return vk_device_set_lost(&dev->vk, "deferred BoFree failed: 0x%x", kr);
   darwin_free_iova(dev, iova, size);
   return VK_SUCCESS;
}

/* The size class of an allocation: a multiple of 4 KiB, then of a quarter of the power of two below it (at most 12.5 % over). */
static uint64_t
darwin_size_class(uint64_t size)
{
   size = (size + 4095) & ~(uint64_t)4095;
   if (size <= 16384)
      return size;
   const uint64_t step = ((uint64_t)1 << (63 - __builtin_clzll(size - 1))) / 4;
   return (size + step - 1) / step * step;
}

/* BOs of at most 1 MiB are kept in a budget of their own (TU_DARWIN_BO_CACHE_SMALL_MB, 16 by default; 0: one budget for every BO,
 * as before), the others in darwin_cache_budget's. On the DroidVM board a new BO is a round trip through the host's one virtio-gpu
 * worker -- 10-35 ms for an 8 KiB one while a transition runs, about as long as for 64 MiB -- and in the render server the pooled
 * 64 MiB blocks it frees took most of the shared budget, so the small BOs of command streams and descriptors went almost as soon
 * as they were cached: 35 % of 20480 allocations reused, 11090 evictions, the misses' new BOs stalling Settings' opening, the app
 * switcher and Spotlight 100-270 ms each. */
/* 0009: the defaults follow the connection's GPU window (the render server's is 2 GiB or more, a large client's 512 MiB or more):
 * the render server keeps six full-screen surfaces and 16 MiB of small BOs, a large client three and 8, a small one two and 4. The
 * surface is the board's panel at 4 bytes a pixel (TU_DARWIN_SURFACE_BYTES, given by the build from the board description): on a
 * 3392x2400 panel 31 MiB, so 186, 93 and 62 MiB, where the 96, 32 and 16 MiB sized for a smaller panel kept about three surfaces for
 * the render server and none for a small client (a BO past its budget is released, 0019). The age (TU_DARWIN_BO_CACHE_AGE_MS) gives
 * back whatever an idle process cached, so a budget costs wired memory only while its client allocates. */
#ifndef TU_DARWIN_SURFACE_BYTES
#define TU_DARWIN_SURFACE_BYTES (3000ull * 2120 * 4)
#endif
static uint64_t
darwin_cache_default_mb(bool small)
{
   const uint64_t window = dw.info.va_size, surface_mb = ((uint64_t)TU_DARWIN_SURFACE_BYTES + (1u << 20) - 1) >> 20;
   if (!window || window >= ((uint64_t)2 << 30))
      return small ? 16 : 6 * surface_mb;
   if (window >= ((uint64_t)512 << 20))
      return small ? 8 : 3 * surface_mb;
   return small ? 4 : 2 * surface_mb;
}

static uint64_t
darwin_cache_small_budget(void)
{
   static uint64_t budget = UINT64_MAX;
   if (budget == UINT64_MAX) {
      const char *text = getenv("TU_DARWIN_BO_CACHE_SMALL_MB");
      budget = (text && *text ? strtoull(text, NULL, 10) : darwin_cache_default_mb(true)) << 20;
   }
   return budget;
}

static bool
darwin_small(uint64_t size)
{
   return size <= ((uint64_t)1 << 20) && darwin_cache_small_budget();
}

static void
darwin_cache_log(struct darwin_retire_state *retire)
{
   const struct darwin_bo_cache_stats *st = &retire->cache_stats;
   fprintf(stderr, "NativeAdreno BO cache: %llu allocations, %llu reused (%llu.%llu%%), %llu cached now (%llu MiB), %llu evicted, %llu flushed, %llu free GPU ranges\n",
           (unsigned long long)st->lookups, (unsigned long long)st->hits, (unsigned long long)(st->hits * 100 / st->lookups),
           (unsigned long long)(st->hits * 1000 / st->lookups % 10), (unsigned long long)retire->cache_count,
           (unsigned long long)(retire->cache_bytes >> 20), (unsigned long long)st->evictions, (unsigned long long)st->flushes,
           (unsigned long long)p_atomic_read(&darwin_conn_va.holes));
   fprintf(stderr, "NativeAdreno BO cache: of BOs up to 1 MiB %llu allocations, %llu reused, %llu KiB cached now, %llu evicted\n",
           (unsigned long long)st->small_lookups, (unsigned long long)st->small_hits, (unsigned long long)(retire->small_bytes >> 10),
           (unsigned long long)st->small_evictions);
   fprintf(stderr, "NativeAdreno BO cache: %llu given back after the age, %llu idle trims, %llu reclaims asked, %llu answered, %llu "
           "BoAlloc waits for memory, %llu of them made it\n", (unsigned long long)st->aged, (unsigned long long)st->trims,
           (unsigned long long)p_atomic_read(&st->reclaims_asked), (unsigned long long)st->reclaims_seen, (unsigned long long)st->retries,
           (unsigned long long)st->retry_wins);
}

/* Drops the cache entry at the index for real. VK_NOT_READY keeps it. */
static VkResult
darwin_cache_evict(struct tu_device *dev, struct darwin_retire_state *retire, unsigned at)
{
   struct darwin_cached_bo *e = &retire->cache[at];
   VkResult result = darwin_release_native(dev, e->handle, e->iova, e->size, &e->mapping, &e->token);
   if (result == VK_NOT_READY)
      return result;
   if (result != VK_SUCCESS) {
      if (retire->failure == VK_SUCCESS)
         retire->failure = result;
      return retire->failure;
   }
   retire->cache_bytes -= e->size;
   if (darwin_small(e->size))
      retire->small_bytes -= e->size;
   *e = retire->cache[--retire->cache_count];
   ++retire->cache_stats.evictions;
   return VK_SUCCESS;
}

/* Detaches retire->cache[at] under retire->lock and drops the lock across IOConnectUnmapMemory64
 * / BoCpuUnmap / BoFree so other threads do not stall on retire->lock during VM unmaps. Callers
 * must not hold pointers or indices into retire->entries or retire->cache across the call.
 * On VK_NOT_READY the entry is reinserted with a fresh stamp (> caller cutoff) so flush/age loops
 * can skip it and continue releasing remaining eligible BOs without re-picking the busy entry. */
static VkResult
darwin_cache_evict_unlocked(struct tu_device *dev, struct darwin_retire_state *retire, unsigned at)
{
   struct darwin_cached_bo e = retire->cache[at];
   retire->cache_bytes -= e.size;
   if (darwin_small(e.size))
      retire->small_bytes -= e.size;
   retire->cache[at] = retire->cache[--retire->cache_count];
   pthread_mutex_unlock(&retire->lock);
   VkResult result = darwin_release_native(dev, e.handle, e.iova, e.size, &e.mapping, &e.token);
   pthread_mutex_lock(&retire->lock);
   if (result == VK_SUCCESS) {
      ++retire->cache_stats.evictions;
   } else if (result == VK_NOT_READY) {
      if (retire->cache_count == retire->cache_capacity) {
         const unsigned cap = retire->cache_capacity ? retire->cache_capacity * 2 : 64;
         struct darwin_cached_bo *grown = (struct darwin_cached_bo *)realloc(retire->cache, cap * sizeof(*grown));
         if (grown) {
            retire->cache = grown;
            retire->cache_capacity = cap;
         }
      }
      if (retire->cache_count < retire->cache_capacity) {
         e.stamp = ++retire->cache_stamp;
         retire->cache[retire->cache_count++] = e;
         retire->cache_bytes += e.size;
         if (darwin_small(e.size))
            retire->small_bytes += e.size;
      } else if (retire->failure == VK_SUCCESS) {
         retire->failure = vk_device_set_lost(&dev->vk, "BO cache cannot grow to retain busy eviction");
      }
   } else if (retire->failure == VK_SUCCESS) {
      retire->failure = result;
   }
   return result;
}

/* The most bytes the cache keeps (TU_DARWIN_BO_CACHE_MB, 96 by default; 0: no limit, as before): past it the least recently cached BOs
 * go as one is put. On a virtual GPU every cached BO is wired guest memory, and memory pressure alone never reached the cache there: the
 * iPadOS 27 render server's cache grew to 434 MiB over a minute of page swipes at 2048x2732 (BOs of every size a frame frees, the
 * classes rarely asked again) while the guest ran out of free pages with 1.4 GiB still counted available, below no pressure level. */
static uint64_t
darwin_cache_budget(void)
{
   static uint64_t budget = UINT64_MAX;
   if (budget == UINT64_MAX) {
      const char *text = getenv("TU_DARWIN_BO_CACHE_MB");
      const uint64_t mb = text && *text ? strtoull(text, NULL, 10) : darwin_cache_default_mb(false);   /* 0009: by the window */
      budget = mb ? mb << 20 : UINT64_MAX - 1;
   }
   return budget;
}

/* Called under retire->lock with a BO whose fence completed. True: the cache took it whole. */
static bool
darwin_cache_put(struct tu_device *dev, struct darwin_retire_state *retire, const struct darwin_retired_bo *bo)
{
   if (retire->cache_count == retire->cache_capacity) {
      const unsigned capacity = retire->cache_capacity ? retire->cache_capacity * 2 : 64;
      struct darwin_cached_bo *cache = (struct darwin_cached_bo *)realloc(retire->cache, capacity * sizeof(*cache));
      if (!cache)
         return false;   /* the BO is released instead */
      retire->cache = cache;
      retire->cache_capacity = capacity;
   }
   /* A BO larger than its budget is released instead: cached, it stayed as the one just put however far past the budget it held
    * the cache (DroidVM: a client's 16 MiB budget kept a freed 32 MiB block of the wallpaper's for good). */
   if (bo->size > (darwin_small(bo->size) ? darwin_cache_small_budget() : darwin_cache_budget()))
      return false;
   retire->cache[retire->cache_count++] = {bo->handle, bo->iova, bo->size, ++retire->cache_stamp, bo->mapping, bo->token,
                                           bo->read_only, os_time_get_nano()};
   retire->cache_bytes += bo->size;
   const bool small = darwin_small(bo->size);
   if (small)
      retire->small_bytes += bo->size;
   if (retire->cache_bytes > retire->cache_stats.bytes_peak)
      retire->cache_stats.bytes_peak = retire->cache_bytes;
   ++retire->cache_stats.inserts;
   /* Past its budget the least recently cached BOs of the same budget go, never the one just put. */
   const uint64_t budget = small ? darwin_cache_small_budget() : darwin_cache_budget();
   while ((small ? retire->small_bytes : retire->cache_bytes - retire->small_bytes) > budget) {
      int oldest = -1;
      for (unsigned i = 0; i < retire->cache_count; ++i) {
         const struct darwin_cached_bo *e = &retire->cache[i];
         if (e->stamp != retire->cache_stamp && darwin_small(e->size) == small &&
             (oldest < 0 || e->stamp < retire->cache[oldest].stamp))
            oldest = (int)i;
      }
      if (oldest < 0 || darwin_cache_evict(dev, retire, (unsigned)oldest) != VK_SUCCESS)
         break;
      if (small)
         ++retire->cache_stats.small_evictions;
   }
   return true;
}

/* The most recently cached BO of a class (its pages are the warmest). A BO the caller needs zeroed must have a CPU view to zero it by;
 * otherwise prefer matching CPU-view state so host-visible allocations reuse mapped BOs and GPU-only ones do not steal them. */
static bool
darwin_cache_get(struct darwin_retire_state *retire, uint64_t size, bool read_only, bool need_mapping,
                 bool want_mapping, struct darwin_cached_bo *out)
{
   retire->last_alloc_ns = os_time_get_nano();
   ++retire->cache_stats.lookups;
   const bool small = darwin_small(size);
   if (small)
      ++retire->cache_stats.small_lookups;
   int best = -1;
   for (unsigned i = 0; i < retire->cache_count; ++i) {
      const struct darwin_cached_bo *e = &retire->cache[i];
      if (e->size < size || e->size - size > size / 4 || e->read_only != read_only || (need_mapping && !e->mapping))
         continue;
      if (best >= 0) {
         const struct darwin_cached_bo *b = &retire->cache[best];
         const bool e_match = !!e->mapping == want_mapping;
         const bool b_match = !!b->mapping == want_mapping;
         if (e_match != b_match ? !e_match : (e->size != b->size ? e->size > b->size : e->stamp <= b->stamp))
            continue;
      }
      best = (int)i;
   }
   if (best >= 0) {
      *out = retire->cache[best];
      retire->cache_bytes -= out->size;
      if (darwin_small(out->size))
         retire->small_bytes -= out->size;
      retire->cache[best] = retire->cache[--retire->cache_count];
      ++retire->cache_stats.hits;
      if (small)
         ++retire->cache_stats.small_hits;
   }
   if (!(retire->cache_stats.lookups & 4095))
      darwin_cache_log(retire);
   return best >= 0;
}

/* Memory ran out (kernel pool or GPU range): everything cached goes back. */
static bool
darwin_cache_flush(struct tu_device *dev, struct darwin_retire_state *retire)
{
   bool any = retire->cache_count != 0;
   const uint64_t cutoff = retire->cache_stamp;
   for (;;) {
      int victim = -1;
      for (unsigned i = 0; i < retire->cache_count; ++i) {
         if (retire->cache[i].stamp <= cutoff) {
            victim = (int)i;
            break;
         }
      }
      if (victim < 0)
         break;
      VkResult evicted = darwin_cache_evict_unlocked(dev, retire, (unsigned)victim);
      if (evicted == VK_NOT_READY) {
         if (retire->failure != VK_SUCCESS)
            break;
         continue;
      }
      if (evicted != VK_SUCCESS)
         break;
   }
   if (any)
      ++retire->cache_stats.flushes;
   return any;
}

/* Called under retire->lock: once per memory-pressure notification the whole cache goes back. */
static void
darwin_cache_trim(struct tu_device *dev, struct darwin_retire_state *retire)
{
   const uint32_t pressure = p_atomic_read(&darwin_memory_pressure);
   if (pressure == retire->pressure_seen)
      return;
   retire->pressure_seen = pressure;
   darwin_cache_flush(dev, retire);
}

/* 0009: how long a cached BO no allocation took stays (TU_DARWIN_BO_CACHE_AGE_MS, 2000 by default; 0: for good, as before). */
static uint64_t
darwin_cache_age_ns(void)
{
   static uint64_t age = UINT64_MAX;
   if (age == UINT64_MAX) {
      const char *text = getenv("TU_DARWIN_BO_CACHE_AGE_MS");
      age = (text && *text ? strtoull(text, NULL, 10) : 2000) * 1000000ull;
   }
   return age;
}

/* 0009: called under retire->lock. The cached BOs older than the age go back to the kernel.
 * While the device is actively allocating, keep small BOs (<= 1 MiB, already bounded by
 * darwin_cache_small_budget) warm so LIFO reuse does not churn CPU-mapped command-stream BOs
 * through IOConnectUnmapMemory64 / IOConnectMapMemory64 every age interval; once idle for `age`,
 * every cached BO goes back. */
static void
darwin_cache_age(struct tu_device *dev, struct darwin_retire_state *retire)
{
   const uint64_t age = darwin_cache_age_ns();
   if (!age || !retire->cache_count)
      return;
   const uint64_t now = os_time_get_nano();
   const bool active = retire->last_alloc_ns &&
                       (now <= retire->last_alloc_ns || now - retire->last_alloc_ns < age);
   const uint64_t cutoff = retire->cache_stamp;
   for (;;) {
      int victim = -1;
      for (unsigned i = 0; i < retire->cache_count; ++i) {
         const struct darwin_cached_bo *e = &retire->cache[i];
         if (e->stamp <= cutoff && !(active && darwin_small(e->size)) &&
             now >= e->cached_ns && now - e->cached_ns >= age) {
            victim = (int)i;
            break;
         }
      }
      if (victim < 0)
         break;
      VkResult evicted = darwin_cache_evict_unlocked(dev, retire, (unsigned)victim);
      if (evicted == VK_NOT_READY) {
         if (retire->failure != VK_SUCCESS)
            break;
         continue;
      }
      if (evicted != VK_SUCCESS)
         break;
      ++retire->cache_stats.aged;
   }
}

/* 0009: called under retire->lock. While something is cached or waits for its fence, the idle trim runs once within the age (a second
 * late at most: the timer's leeway lets the system coalesce its wake-up); nothing is armed while there is nothing to give back. */
static void
darwin_trim_arm(struct darwin_retire_state *retire)
{
   const uint64_t age = darwin_cache_age_ns();
   if (!age || !retire->trim_timer || retire->trim_armed || (!retire->cache_count && !retire->count))
      return;
   retire->trim_armed = true;
   dispatch_source_set_timer(retire->trim_timer, dispatch_time(DISPATCH_TIME_NOW, (int64_t)age), DISPATCH_TIME_FOREVER,
                             age / 2 < 1000000000ull ? age / 2 : 1000000000ull);
}

/* 0009: the devices of this process, for the reclaim notification and the memory-pressure source (they wake each one's trim now). */
static pthread_mutex_t darwin_devices_lock = PTHREAD_MUTEX_INITIALIZER;
static struct darwin_retire_state *darwin_devices[8];

static void
darwin_kick_devices(void)
{
   pthread_mutex_lock(&darwin_devices_lock);
   for (unsigned i = 0; i < ARRAY_SIZE(darwin_devices); ++i) {
      struct darwin_retire_state *retire = darwin_devices[i];
      if (retire && retire->trim_timer)
         dispatch_source_set_timer(retire->trim_timer, DISPATCH_TIME_NOW, DISPATCH_TIME_FOREVER, 0);
   }
   pthread_mutex_unlock(&darwin_devices_lock);
}

/* 0009: every GPU process gives its cache back (another one's BoAlloc found no memory), at most every 50 ms from this one. */
static void
darwin_ask_reclaim(struct darwin_retire_state *retire)
{
   static uint64_t last;
   const uint64_t now = os_time_get_nano(), then = p_atomic_read(&last);
   if (then && now - then < 50000000ull)
      return;
   p_atomic_set(&last, now);
   p_atomic_inc(&retire->cache_stats.reclaims_asked);
   notify_post(DARWIN_RECLAIM_NOTIFICATION);
}

static VkResult darwin_reap_locked(struct tu_device *dev, struct darwin_retire_state *retire);

/* 0009: the trim timer's handler (its serial queue): the freed BOs whose fence passed and the cached BOs past the age go back; after a
 * memory-pressure or reclaim notification everything cached does. Armed again while something is left. */
static void
darwin_trim_fire(void *context)
{
   struct darwin_retire_state *retire = (struct darwin_retire_state *)context;
   pthread_mutex_lock(&retire->lock);
   retire->trim_armed = false;
   ++retire->cache_stats.trims;
   if (darwin_reap_locked(retire->dev, retire) == VK_SUCCESS) {
      const uint32_t pressure = p_atomic_read(&darwin_memory_pressure);
      if (pressure != retire->pressure_seen)
         ++retire->cache_stats.reclaims_seen;
      darwin_cache_trim(retire->dev, retire);
      darwin_cache_age(retire->dev, retire);
      darwin_trim_arm(retire);
   }
   pthread_mutex_unlock(&retire->lock);
}

/* The process's memory-pressure source, made once: libdispatch delivers the kernel's memorystatus levels to it. */
static void
darwin_watch_memory_pressure(void)
{
   static pthread_once_t once = PTHREAD_ONCE_INIT;
   pthread_once(&once, [] {
      /* 0009: the reclaim notification of another GPU process (darwin_ask_reclaim): the cache goes back now, as on memory pressure. */
      int token = 0;
      notify_register_dispatch(DARWIN_RECLAIM_NOTIFICATION, &token, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^(int) {
         p_atomic_inc(&darwin_memory_pressure);
         darwin_kick_devices();
      });
      /* Also the process's own limit (libdispatch's DISPATCH_MEMORYPRESSURE_PROC_LIMIT_WARN 0x10 and _CRITICAL 0x20, source_private.h):
       * jetsam ends a process at its footprint limit with no system-wide level reached, and a cached BO's CPU view counts in that
       * footprint (as IOKit-mapped memory) -- a widget extension or a daemon with a limit of tens of MiB. */
      const unsigned long proc_limit = 0x10 | 0x20;
      dispatch_source_t source = dispatch_source_create(DISPATCH_SOURCE_TYPE_MEMORYPRESSURE, 0,
                                                        DISPATCH_MEMORYPRESSURE_WARN | DISPATCH_MEMORYPRESSURE_CRITICAL | proc_limit,
                                                        dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
      if (!source)
         source = dispatch_source_create(DISPATCH_SOURCE_TYPE_MEMORYPRESSURE, 0,
                                         DISPATCH_MEMORYPRESSURE_WARN | DISPATCH_MEMORYPRESSURE_CRITICAL,
                                         dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
      if (!source)
         return;
      dispatch_source_set_event_handler_f(source, [](void *) { p_atomic_inc(&darwin_memory_pressure); darwin_kick_devices(); });
      dispatch_activate(source);
   });
}

/* Called under retire->lock. All fence polls are nonblocking. Failed/uncertain
 * releases retain the record and the IOVA; a busy BO is retried by a later sweep. */
static VkResult
darwin_reap_locked(struct tu_device *dev, struct darwin_retire_state *retire)
{
   if (retire->failure != VK_SUCCESS)
      return retire->failure;
   /* Cache only within this sweep. Persisting a bare 32-bit fence across sweeps
    * could mistake a later wrapped value for an old observed completion. */
   uint32_t completed_fence = 0, pending_fence = 0;
   bool have_completed_fence = false, have_pending_fence = false;
   /* Every entry is looked at, not only the oldest: one BO behind a fence still in flight must not hold back the completed ones queued
    * after it (they would miss the cache). Entries that are not done yet keep their order at the front of the ring. */
   const unsigned total = retire->count;
   unsigned kept = 0;
   for (unsigned i = 0; i < total; ++i) {
      struct darwin_retired_bo *bo = &retire->entries[(retire->head + i) % retire->capacity];
      bool ready = true;
      if (bo->fence) {
         if (have_pending_fence && bo->fence == pending_fence) {
            ready = false;
         } else if (!have_completed_fence || bo->fence != completed_fence) {
            VkResult result = dw_wait_fence_raw(dev, bo->fence, 0);
            if (result == VK_TIMEOUT) {
               ready = false;
               have_pending_fence = true;
               pending_fence = bo->fence;
            } else if (result != VK_SUCCESS) {
               return retire->failure = result;
            } else {
               have_completed_fence = true;
               completed_fence = bo->fence;
            }
         }
      }
      if (ready && !(bo->cacheable && darwin_cache_put(dev, retire, bo))) {
         VkResult released = darwin_release_native(dev, bo->handle, bo->iova, bo->size, &bo->mapping, &bo->token);
         if (released == VK_NOT_READY)
            ready = false;   /* the kernel still holds it: try again at the next sweep */
         else if (released != VK_SUCCESS) {
            if (retire->failure == VK_SUCCESS)
               retire->failure = released;
            return retire->failure;
         }
      }
      if (ready) {
         ++retire->reaped;
      } else {
         retire->entries[(retire->head + kept) % retire->capacity] = *bo;
         ++kept;
      }
   }
   for (unsigned i = kept; i < total; ++i)
      retire->entries[(retire->head + i) % retire->capacity] = {};
   retire->count = kept;
   darwin_trim_arm(retire);   /* 0009: something cached or waiting: the idle trim gives it back if nothing else does */
   return VK_SUCCESS;
}

static VkResult
darwin_collect_retired(struct tu_device *dev)
{
   struct darwin_retire_state *retire = (struct darwin_retire_state *)dev->darwin_retire;
   pthread_mutex_lock(&retire->lock);
   VkResult result = darwin_reap_locked(dev, retire);
   if (result == VK_SUCCESS) {
      darwin_cache_trim(dev, retire);
      if (!retire->trim_timer)
         darwin_cache_age(dev, retire);   /* fallback when no idle-trim timer exists */
   }
   pthread_mutex_unlock(&retire->lock);
   return result;
}

/* Staged deterministic capacity recovery across VA, BoAlloc, BoImport and BoMap (no global failure cooldown). */
static void
darwin_capacity_snapshot(struct tu_device *dev, const char *stage, uint64_t bytes)
{
   static const char *stages[] = {"iova", "alloc", "import", "map", "sparse-iova"};
   static uint64_t failures[ARRAY_SIZE(stages) + 1];
   unsigned index = 0;
   while (index < ARRAY_SIZE(stages) && strcmp(stage, stages[index]))
      ++index;
   const uint64_t n = p_atomic_inc_return(&failures[index]);
   uint64_t mark = 1;
   while (mark < n && mark <= UINT64_MAX / 10)
      mark *= 10;
   if (mark != n)
      return;
   struct darwin_retire_state *retire = (struct darwin_retire_state *)dev->darwin_retire;
   pthread_mutex_lock(&retire->lock);
   pthread_mutex_lock(&darwin_va_lock);
   const uint64_t used = darwin_conn_va.used, holes = darwin_conn_va.holes;
   struct rb_node *last = rb_tree_last(&darwin_conn_va.size);
   const uint64_t largest = last ? rb_node_data(struct darwin_va_hole, last, by_size)->size : 0;
   pthread_mutex_unlock(&darwin_va_lock);
   const uint64_t cached = retire->cache_bytes, pending = retire->count;
   const VkResult failure = retire->failure;
   pthread_mutex_unlock(&retire->lock);
   mesa_loge("NativeAdreno capacity: pid=%d stage=%s state=post-rollback request=%llu va=%llu/%llu largest=%llu holes=%llu "
             "heap=%llu/%llu cached=%llu pending=%llu failure=%d count=%llu",
             getpid(), stage, (unsigned long long)bytes, (unsigned long long)used,
             (unsigned long long)dev->physical_device->va_size, (unsigned long long)largest,
             (unsigned long long)holes, (unsigned long long)vk_memory_budget_used(dev->physical_device->memory_budget, 0),
             (unsigned long long)dev->physical_device->heap.size, (unsigned long long)cached,
             (unsigned long long)pending, failure, (unsigned long long)n);
}

static VkResult
darwin_reap_and_flush_one(struct tu_device *d, struct darwin_retire_state *r, bool *reclaimed)
{
   pthread_mutex_lock(&r->lock);
   pthread_mutex_lock(&darwin_va_lock);
   const uint64_t before_va = darwin_conn_va.used;
   pthread_mutex_unlock(&darwin_va_lock);
   const unsigned before_held = r->count + r->cache_count;
   const uint64_t before_evictions = r->cache_stats.evictions;

   VkResult collected = darwin_reap_locked(d, r);
   if (collected == VK_SUCCESS)
      darwin_cache_flush(d, r);

   pthread_mutex_lock(&darwin_va_lock);
   const uint64_t after_va = darwin_conn_va.used;
   pthread_mutex_unlock(&darwin_va_lock);
   const unsigned after_held = r->count + r->cache_count;

   if (after_va < before_va || after_held < before_held || r->cache_stats.evictions > before_evictions)
      *reclaimed = true;

   if (collected != VK_SUCCESS && r->failure == VK_SUCCESS)
      r->failure = collected;
   collected = r->failure != VK_SUCCESS ? r->failure : collected;
   pthread_mutex_unlock(&r->lock);
   return collected;
}

static VkResult
darwin_drain_local_caches(struct tu_device *dev, struct darwin_retire_state *retire, bool *reclaimed)
{
   VkResult collected = darwin_reap_and_flush_one(dev, retire, reclaimed);
   if (collected != VK_SUCCESS)
      return collected;
   pthread_mutex_lock(&darwin_devices_lock);
   for (unsigned i = 0; i < ARRAY_SIZE(darwin_devices); ++i) {
      struct darwin_retire_state *other = darwin_devices[i];
      if (!other || other == retire)
         continue;
      VkResult r = darwin_reap_and_flush_one(other->dev, other, reclaimed);
      if (r != VK_SUCCESS && collected == VK_SUCCESS)
         collected = r;
   }
   pthread_mutex_unlock(&darwin_devices_lock);
   return collected;
}

static void
darwin_newest_retire_fence_locked(const struct darwin_retire_state *r, bool *found, uint32_t *newest)
{
   for (unsigned i = 0; i < r->count; ++i) {
      const struct darwin_retired_bo *bo = &r->entries[(r->head + i) % r->capacity];
      if (!bo->fence)
         continue;
      if (!*found || (uint32_t)(*newest - bo->fence) >= 0x40000000u ||
          (int32_t)(bo->fence - *newest) > 0) {
         *newest = bo->fence;
         *found = true;
      }
   }
}

static VkResult
darwin_wait_local_retirement(struct tu_device *dev, struct darwin_retire_state *retire, bool *reclaimed)
{
   bool found = false;
   uint32_t wait_fence = 0;

   pthread_mutex_lock(&retire->lock);
   darwin_newest_retire_fence_locked(retire, &found, &wait_fence);
   pthread_mutex_unlock(&retire->lock);

   pthread_mutex_lock(&darwin_devices_lock);
   for (unsigned i = 0; i < ARRAY_SIZE(darwin_devices); ++i) {
      struct darwin_retire_state *other = darwin_devices[i];
      if (!other || other == retire)
         continue;
      pthread_mutex_lock(&other->lock);
      darwin_newest_retire_fence_locked(other, &found, &wait_fence);
      pthread_mutex_unlock(&other->lock);
   }
   pthread_mutex_unlock(&darwin_devices_lock);

   if (!found)
      return VK_SUCCESS;

   /* Bounded 5 s kernel fence wait matching darwin_release_all; hangcheck terminates a wedged ring sooner. */
   VkResult wr = dw_wait_fence_raw(dev, wait_fence, os_time_get_nano() + 5000000000ull);
   if (wr != VK_SUCCESS && wr != VK_TIMEOUT) {
      pthread_mutex_lock(&retire->lock);
      if (retire->failure == VK_SUCCESS)
         retire->failure = wr;
      pthread_mutex_unlock(&retire->lock);
      return wr;
   }
   return darwin_drain_local_caches(dev, retire, reclaimed);
}

static bool
darwin_capacity_retry_staged(struct tu_device *dev, const char *stage, uint64_t bytes,
                             unsigned retries, unsigned *ipc_waits)
{
   struct darwin_retire_state *retire = (struct darwin_retire_state *)dev->darwin_retire;
   if (!retire || retries >= 8)
      return false;
   if (!retries)
      darwin_capacity_snapshot(dev, stage, bytes);

   const bool local_only = !strcmp(stage, "iova") || !strcmp(stage, "sparse-iova");

   /* Tier 1: drain this process's completed retire queue and BO caches with zero sleep and zero IPC. */
   bool reclaimed = false;
   VkResult collected = darwin_drain_local_caches(dev, retire, &reclaimed);
   if (collected != VK_SUCCESS)
      return false;
   if (reclaimed) {
      pthread_mutex_lock(&retire->lock);
      ++retire->cache_stats.retries;
      pthread_mutex_unlock(&retire->lock);
      return true;
   }

   /* Tier 2: synchronously wait on this process's in-flight retirement fences and reclaim immediately. */
   collected = darwin_wait_local_retirement(dev, retire, &reclaimed);
   if (collected != VK_SUCCESS)
      return false;
   if (reclaimed) {
      pthread_mutex_lock(&retire->lock);
      ++retire->cache_stats.retries;
      pthread_mutex_unlock(&retire->lock);
      return true;
   }

   /* Connection-private IOVA cannot be freed by other processes; stop immediately once local BOs are drained. */
   if (local_only)
      return false;

   /* Tier 3: local caches and retiring BOs are empty; notify peer GPU processes via darwin_ask_reclaim (at most 3 waits). */
   const unsigned wait_idx = ipc_waits ? *ipc_waits : retries;
   if (wait_idx >= 3)
      return false;
   if (ipc_waits)
      ++(*ipc_waits);
   darwin_ask_reclaim(retire);
   usleep(4000u << wait_idx);
   pthread_mutex_lock(&retire->lock);
   ++retire->cache_stats.retries;
   pthread_mutex_unlock(&retire->lock);
   bool after_ipc = false;
   return darwin_drain_local_caches(dev, retire, &after_ipc) == VK_SUCCESS;
}

VkResult
tu_darwin_capacity_result(struct tu_device *dev, VkResult result)
{
   struct darwin_retire_state *retire = (struct darwin_retire_state *)dev->darwin_retire;
   if (!retire)
      return result;
   pthread_mutex_lock(&retire->lock);
   if (retire->failure != VK_SUCCESS)
      result = retire->failure;
   pthread_mutex_unlock(&retire->lock);
   return result;
}

extern "C" __attribute__((visibility("default"))) bool tu_darwin_capacity_counts(uint64_t out[14]);
extern "C" __attribute__((visibility("default"))) bool
tu_darwin_capacity_counts(uint64_t out[14])
{
   if (!out)
      return false;
   memset(out, 0, 14 * sizeof(*out));
   pthread_mutex_lock(&darwin_devices_lock);
   struct darwin_retire_state *retire = NULL;
   for (unsigned i = 0; i < ARRAY_SIZE(darwin_devices); ++i)
      if (darwin_devices[i]) {
         retire = darwin_devices[i];
         break;
      }
   if (retire) {
      struct tu_device *dev = retire->dev;
      pthread_mutex_lock(&retire->lock);
      pthread_mutex_lock(&darwin_va_lock);
      out[0] = darwin_conn_va.used;
      out[1] = dev->physical_device->va_size;
      struct rb_node *last = rb_tree_last(&darwin_conn_va.size);
      out[2] = last ? rb_node_data(struct darwin_va_hole, last, by_size)->size : 0;
      out[3] = darwin_conn_va.holes;
      pthread_mutex_unlock(&darwin_va_lock);
      out[4] = vk_memory_budget_used(dev->physical_device->memory_budget, 0);
      out[5] = dev->physical_device->heap.size;
      out[6] = retire->cache_bytes;
      out[7] = retire->count;
      out[8] = retire->cache_stats.retries;
      out[9] = retire->cache_stats.retry_wins;
      out[10] = p_atomic_read(&retire->cache_stats.reclaims_asked);
      out[11] = retire->cache_stats.reclaims_seen;
      out[12] = retire->failure;
      out[13] = 1;
      pthread_mutex_unlock(&retire->lock);
   }
   pthread_mutex_unlock(&darwin_devices_lock);
   return retire != NULL;
}

static void
darwin_capacity_done(struct tu_device *dev, unsigned retries, bool made)
{
   if (!retries)
      return;
   struct darwin_retire_state *retire = (struct darwin_retire_state *)dev->darwin_retire;
   static uint64_t outcomes[2];
   if (made) {
      pthread_mutex_lock(&retire->lock);
      ++retire->cache_stats.retry_wins;
      pthread_mutex_unlock(&retire->lock);
   }
   const uint64_t n = p_atomic_inc_return(&outcomes[made]);
   uint64_t mark = 1;
   while (mark < n)
      mark *= 10;
   if (mark == n)
      mesa_loge("NativeAdreno: capacity recovery %s after %u attempt%s (%llu time%s)",
                made ? "succeeded" : "exhausted", retries, retries == 1 ? "" : "s",
                (unsigned long long)n, n == 1 ? "" : "s");
}

static VkResult
darwin_map_failure(struct tu_device *dev, uint64_t handle, uint64_t iova,
                   uint64_t size, kern_return_t map_error, bool owns_iova = true)
{
   NativeAdrenoAbiBoFree release = {.handle = handle};
   kern_return_t cleanup = dw_call(NativeAdrenoMethodBoFree, &release, sizeof(release), NULL, 0);
   if (cleanup == KERN_SUCCESS) {
      if (owns_iova)   /* a lazy BO's address is its VMA's (darwin_sparse_vma_finish frees it) */
         darwin_free_iova(dev, iova, size);
      if (dw_connection_failed(map_error))
         return vk_device_set_lost(&dev->vk, "BoMap failed: 0x%x", map_error);
      return vk_errorf(dev, VK_ERROR_OUT_OF_DEVICE_MEMORY, "BoMap failed: 0x%x", map_error);
   }
   /* A failed map may have modified tables. Unknown cleanup never authorizes
    * reusing its IOVA, even though no tu_bo could be published to the caller. */
   struct darwin_retire_state *retire = (struct darwin_retire_state *)dev->darwin_retire;
   pthread_mutex_lock(&retire->lock);
   retire->failure = vk_device_set_lost(&dev->vk, "BoMap cleanup failed: 0x%x; retaining native allocation and IOVA", cleanup);
   VkResult result = retire->failure;
   pthread_mutex_unlock(&retire->lock);
   return result;
}

/* ---- buffer objects ---- */

/* The largest BO this connection can use (2026-11-12): the kernel's per-object limit (Query's max_bo_bytes: Adreno830 upstream 256 MiB,
 * piano's macOS kernel its GPU window), and never more than the window GetDeviceInfo gave it, which every BO must be mapped in. The
 * memory allocation, buffer and image resource limits are capped at it (max_bo_size, 0004); a larger BO is refused before the kernel. */
static uint64_t
darwin_object_limit(void)
{
   uint64_t limit = dw.params.max_bo_bytes;
   if (dw.info.va_size && dw.info.va_size < limit)
      limit = dw.info.va_size;
   return limit & ~(uint64_t)4095;
}

/* The physical device whose limits tu_darwin_limits answers (one per process). */
static struct tu_physical_device *darwin_limits_device;

/* The limits this process's allocations meet, for the Metal frontend's answers and its console line (frontend 0003): [0] the kernel's
 * per-object limit (Query's max_bo_bytes), [1] the device's GPU window, [2] Turnip's per-object limit (max_bo_size:
 * maxMemoryAllocationSize, maxBufferSize, images' maxResourceSize), [3] the memory heap, [4] maxImageDimension1D, [5] 2D, [6] 3D,
 * [7] cube, [8] maxImageArrayLayers, [9] maxTexelBufferElements, [10] maxMemoryAllocationSize as reported, [11] 0. All 0 before a
 * physical device exists. */
extern "C" __attribute__((visibility("default"))) void tu_darwin_limits(uint64_t out[12]);
extern "C" __attribute__((visibility("default"))) void
tu_darwin_limits(uint64_t out[12])
{
   memset(out, 0, 12 * sizeof(uint64_t));
   const struct tu_physical_device *pdev = darwin_limits_device;
   if (!pdev)
      return;
   const struct vk_properties *props = &pdev->vk.properties;
   out[0] = dw.params.max_bo_bytes;
   out[1] = pdev->va_size;
   out[2] = pdev->max_bo_size;
   out[3] = pdev->heap.size;
   out[4] = props->maxImageDimension1D;
   out[5] = props->maxImageDimension2D;
   out[6] = props->maxImageDimension3D;
   out[7] = props->maxImageDimensionCube;
   out[8] = props->maxImageArrayLayers;
   out[9] = props->maxTexelBufferElements;
   out[10] = props->maxMemoryAllocationSize;
}

/* A BO of 256 MiB or more on stderr, each one larger than every one before it in this process: what the per-object limit and the
 * memory are up against (a 16384x16384 texture is 1 GiB at 4 bytes a texel). */
static void
darwin_note_large_bo(struct tu_device *dev, uint64_t size)
{
   static uint64_t largest;
   if (size < ((uint64_t)256 << 20))
      return;
   for (uint64_t seen = p_atomic_read(&largest); size > seen; seen = p_atomic_read(&largest)) {
      if (p_atomic_cmpxchg(&largest, seen, size) != seen)
         continue;
      mesa_logi("NativeAdreno: a BO of %llu MiB, the largest so far (per-object limit %llu MiB, GPU window %llu MiB)",
                (unsigned long long)((size + (1u << 20) - 1) >> 20), (unsigned long long)(dev->physical_device->max_bo_size >> 20),
                (unsigned long long)(dev->physical_device->va_size >> 20));
      return;
   }
}

/* A BO past the kernel's per-object limit (max_bo_size, Query's max_bo_bytes) is refused here, as maxMemoryAllocationSize says, instead
 * of a kernel BadArgument; the first such request and then every 10th, 100th, ... is named on stderr. */
static bool
darwin_past_bo_limit(struct tu_device *dev, uint64_t size, const char *what)
{
   const uint64_t limit = dev->physical_device->max_bo_size;
   if (!limit || size <= limit)
      return false;
   static uint64_t refusals;
   const uint64_t refused = p_atomic_inc_return(&refusals);
   uint64_t mark = 1;
   while (mark < refused)
      mark *= 10;
   if (mark == refused)
      mesa_loge("NativeAdreno: a %s of %llu MiB is past the per-object limit of %llu MiB (maxMemoryAllocationSize: the kernel's "
                "%llu MiB, GPU window %llu MiB); refused (%llu time%s)", what, (unsigned long long)((size + (1u << 20) - 1) >> 20),
                (unsigned long long)(limit >> 20), (unsigned long long)(dw.params.max_bo_bytes >> 20),
                (unsigned long long)(dev->physical_device->va_size >> 20), (unsigned long long)refused, refused == 1 ? "" : "s");
   return true;
}

static VkResult
darwin_bo_init(struct tu_device *dev, struct vk_object_base *base,
               struct tu_bo **out_bo, uint64_t size, uint64_t align, uint64_t client_iova,
               VkMemoryPropertyFlags mem_property,
               enum tu_bo_alloc_flags flags, struct tu_sparse_vma *lazy_vma,
               const char *name)
{
   /* align (bo_init, bo_init_dmabuf, sparse_vma_init) is always 0: has_iova_align stays false, so
    * VALVE_buffer_device_address_allocation_alignment is not offered. */
   MESA_TRACE_FUNC();
   /* A lazily allocated memory's BO (tu_allocate_lazy_memory, the first pass that needs its memory) is made at its VMA's address,
    * which the VMA keeps, and is never cached: it goes with the memory, as it came. */
   VkResult collected = darwin_collect_retired(dev);
   if (collected != VK_SUCCESS)
      return collected;
   if (darwin_past_bo_limit(dev, size, "BO"))
      return vk_error(dev, VK_ERROR_OUT_OF_DEVICE_MEMORY);

   struct darwin_retire_state *retire = (struct darwin_retire_state *)dev->darwin_retire;
   /* TU_DARWIN_BO_CACHE=0 turns the cache off (the host checks of the release paths need every free to reach the kernel). */
   static const bool cache_enabled = debug_get_bool_option("TU_DARWIN_BO_CACHE", true);
   const bool cacheable = cache_enabled && !(flags & TU_BO_ALLOC_REPLAYABLE) && !lazy_vma;
   const bool read_only = !!(flags & TU_BO_ALLOC_GPU_READ_ONLY);
   /* A BO larger than its cache budget is released when it is freed (darwin_cache_put): it keeps its own size instead of its size class,
    * which held up to a quarter more for nothing (a 16384x16384 texture, 1 GiB and its UBWC metadata, asked 1.25 GiB of the kernel). */
   const uint64_t size_class = darwin_size_class(size);
   const bool fits_cache = size_class <= (darwin_small(size_class) ? darwin_cache_small_budget() : darwin_cache_budget());
   uint64_t alloc_size = cacheable && fits_cache ? size_class : size;

   uint64_t iova = 0, handle = 0;
   void *cached_mapping = NULL;
   uint32_t cached_token = 0;
   bool reused = false;
   if (cacheable) {
      struct darwin_cached_bo hit;
      const bool need_mapping = !!(flags & TU_BO_ALLOC_INTERNAL_RESOURCE);
      const bool want_mapping = need_mapping || !!(mem_property & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
      pthread_mutex_lock(&retire->lock);
      reused = darwin_cache_get(retire, alloc_size, read_only, need_mapping, want_mapping, &hit);
      pthread_mutex_unlock(&retire->lock);
      if (reused) {
         handle = hit.handle;
         alloc_size = hit.size;
         iova = hit.iova;
         cached_mapping = hit.mapping;
         cached_token = hit.token;
         /* Device-internal BOs may rely on the zeroes a new BO has; application memory may not. */
         if ((flags & TU_BO_ALLOC_INTERNAL_RESOURCE) && cached_mapping)
            memset(cached_mapping, 0, size);
      }
   }

   unsigned retries = 0, ipc_waits = 0;
   for (; !reused;) {
      VkResult result = VK_SUCCESS;
      if (lazy_vma)
         iova = lazy_vma->msm.iova;
      else
         result = darwin_allocate_iova(dev, alloc_size, client_iova, flags, &iova);
      if (result != VK_SUCCESS) {
         if (result == VK_ERROR_OUT_OF_DEVICE_MEMORY &&
             darwin_capacity_retry_staged(dev, "iova", alloc_size, retries, &ipc_waits)) {
            ++retries;
            continue;
         }
         darwin_capacity_done(dev, retries, false);
         return tu_darwin_capacity_result(dev, result);
      }

      NativeAdrenoAbiBoAlloc alloc = {.bytes = alloc_size, .align_log2 = 12, .contiguous = 0};
      NativeAdrenoAbiBoAllocReply reply = {};
      kern_return_t kr = dw_call(NativeAdrenoMethodBoAlloc, &alloc, sizeof(alloc), &reply, sizeof(reply));
      if (kr != KERN_SUCCESS) {
         if (!lazy_vma)
            darwin_free_iova(dev, iova, alloc_size);
         if (dw_connection_failed(kr)) {
            darwin_capacity_done(dev, retries, false);
            return tu_darwin_capacity_result(dev, vk_device_set_lost(&dev->vk, "BoAlloc failed: 0x%x", kr));
         }
         if ((kr == kIOReturnNoMemory || kr == kIOReturnNoResources) &&
             darwin_capacity_retry_staged(dev, "alloc", alloc_size, retries, &ipc_waits)) {
            ++retries;
            continue;
         }
         darwin_capacity_done(dev, retries, false);
         return tu_darwin_capacity_result(dev, vk_errorf(dev, VK_ERROR_OUT_OF_DEVICE_MEMORY, "BoAlloc failed: 0x%x", kr));
      }

      NativeAdrenoAbiBoMap map = {
         .handle = reply.handle,
         .iova = iova,
         .permissions = read_only ? 1u : 3u,
         .writeback = 0,
         .shareability = 2,
      };
      NativeAdrenoAbiBoMapReply mapped = {};
      kr = dw_call(NativeAdrenoMethodBoMap, &map, sizeof(map), &mapped, sizeof(mapped));
      if (kr != KERN_SUCCESS) {
         result = darwin_map_failure(dev, reply.handle, iova, alloc_size, kr, !lazy_vma);
         if (result != VK_ERROR_DEVICE_LOST &&
             (kr == kIOReturnNoMemory || kr == kIOReturnNoResources) &&
             darwin_capacity_retry_staged(dev, "map", alloc_size, retries, &ipc_waits)) {
            ++retries;
            continue;
         }
         darwin_capacity_done(dev, retries, false);
         return tu_darwin_capacity_result(dev, result);
      }
      darwin_capacity_done(dev, retries, true);
      handle = reply.handle;
      if (lazy_vma)   /* its address now goes with the BO (darwin_bo_finish), not with the VMA */
         lazy_vma->msm.backs_lazy_bo = true;
      darwin_note_large_bo(dev, alloc_size);
      break;
   }

   uint32_t gem_handle = (uint32_t)handle;
   struct tu_bo *bo = tu_device_lookup_bo(dev, gem_handle);
   assert(bo && bo->gem_handle == 0);

   name = tu_debug_bos_add(dev, size, name);

   *bo = (struct tu_bo) {
      .gem_handle = gem_handle,
      .size = size,
      .iova = iova,
      .name = name,
      .refcnt = 1,
      .implicit_sync = !!(flags & TU_BO_ALLOC_IMPLICIT_SYNC),
      .base = base,
      .unique_id = handle,
   };
   bo->darwin_handle = handle;
   bo->darwin_alloc_size = cacheable ? alloc_size : 0;
   bo->darwin_read_only = read_only;
   if (reused && cached_mapping) {
      bo->map = cached_mapping;
      bo->darwin_token = cached_token;
      bo->never_unmap = true;
   }

   tu_dump_bo_init(dev, bo);
   darwin_check_bo_live(bo, true);
   TU_RMV(bo_allocate, dev, bo);

   *out_bo = bo;
   if (flags & TU_BO_ALLOC_INTERNAL_RESOURCE) {
      TU_RMV(internal_resource_create, dev, bo);
      TU_RMV(resource_name, dev, bo, name);
   }
   return VK_SUCCESS;
}

/* VK_EXT_external_memory_host: the kernel pins the caller's pages (an IOSurface's) as a BO, which is then mapped into the GPU like any
 * other. The CPU keeps the caller's own mapping, so there is no CPU-map token and the BO is "mapped" at the caller's pointer. */
static VkResult
darwin_bo_init_host(struct tu_device *dev, struct tu_bo **out_bo, void *pointer, uint64_t size)
{
   if (!(dw.params.flags & NativeAdrenoParamsHostImport))
      return vk_error(dev, VK_ERROR_INVALID_EXTERNAL_HANDLE);
   if (darwin_past_bo_limit(dev, size, "host import"))
      return vk_error(dev, VK_ERROR_INVALID_EXTERNAL_HANDLE);
   VkResult collected = darwin_collect_retired(dev);
   if (collected != VK_SUCCESS)
      return collected;
   uint64_t iova = 0;
   unsigned retries = 0, ipc_waits = 0;
   NativeAdrenoAbiBoAllocReply reply = {};
   for (;;) {
      VkResult result = darwin_allocate_iova(dev, size, 0, TU_BO_ALLOC_NO_FLAGS, &iova);
      const char *stage = "iova";
      bool capacity = result == VK_ERROR_OUT_OF_DEVICE_MEMORY;
      if (result == VK_SUCCESS) {
         NativeAdrenoAbiBoImport import = {.address = (uint64_t)(uintptr_t)pointer, .bytes = size};
         reply = {};
         kern_return_t kr = dw_call(NativeAdrenoMethodBoImport, &import, sizeof(import), &reply, sizeof(reply));
         if (kr != KERN_SUCCESS) {
            darwin_free_iova(dev, iova, size);
            if (dw_connection_failed(kr)) {
               darwin_capacity_done(dev, retries, false);
               return tu_darwin_capacity_result(dev, vk_device_set_lost(&dev->vk, "BoImport failed: 0x%x", kr));
            }
            capacity = kr == kIOReturnNoMemory || kr == kIOReturnNoResources;
            stage = "import";
            result = vk_errorf(dev, capacity ? VK_ERROR_OUT_OF_DEVICE_MEMORY : VK_ERROR_INVALID_EXTERNAL_HANDLE,
                               "BoImport failed: 0x%x", kr);
         } else {
            NativeAdrenoAbiBoMap map = {.handle = reply.handle, .iova = iova, .permissions = 3u, .writeback = 0, .shareability = 2};
            NativeAdrenoAbiBoMapReply mapped = {};
            kr = dw_call(NativeAdrenoMethodBoMap, &map, sizeof(map), &mapped, sizeof(mapped));
            if (kr == KERN_SUCCESS) {
               darwin_capacity_done(dev, retries, true);
               break;
            }
            result = darwin_map_failure(dev, reply.handle, iova, size, kr);
            capacity = result != VK_ERROR_DEVICE_LOST &&
                       (kr == kIOReturnNoMemory || kr == kIOReturnNoResources);
            stage = "map";
         }
      }
      if (capacity && darwin_capacity_retry_staged(dev, stage, size, retries, &ipc_waits)) {
         ++retries;
         continue;
      }
      darwin_capacity_done(dev, retries, false);
      return tu_darwin_capacity_result(dev, result);
   }

   uint32_t gem_handle = (uint32_t)reply.handle;
   struct tu_bo *bo = tu_device_lookup_bo(dev, gem_handle);
   assert(bo && bo->gem_handle == 0);
   *bo = (struct tu_bo) {
      .gem_handle = gem_handle,
      .size = size,
      .iova = iova,
      .name = tu_debug_bos_add(dev, size, "host import"),
      .refcnt = 1,
      .unique_id = reply.handle,
   };
   bo->darwin_handle = reply.handle;
   bo->darwin_token = 0;
   bo->map = pointer;
   bo->never_unmap = true;
   tu_dump_bo_init(dev, bo);
   darwin_check_bo_live(bo, true);
   TU_RMV(bo_allocate, dev, bo);
   *out_bo = bo;
   return VK_SUCCESS;
}

static VkResult
darwin_bo_init_dmabuf(struct tu_device *dev, struct tu_bo **out_bo,
                      uint64_t size, uint64_t align, enum tu_bo_alloc_flags flags, int prime_fd)
{
   /* Darwin has no dmabuf; the later equivalent is an IOSurface import. */
   return vk_error(dev, VK_ERROR_FEATURE_NOT_PRESENT);
}

static int
darwin_bo_export_dmabuf(struct tu_device *dev, struct tu_bo *bo)
{
   return -1;
}

static VkResult
darwin_bo_map(struct tu_device *dev, struct tu_bo *bo, void *placed_addr)
{
   NativeAdrenoAbiBoCpuMap req = {.handle = bo->darwin_handle};
   NativeAdrenoAbiBoCpuMapReply reply = {};
   kern_return_t kr = dw_call(NativeAdrenoMethodBoCpuMap, &req, sizeof(req), &reply, sizeof(reply));
   if (kr != KERN_SUCCESS) {
      if (dw_connection_failed(kr))
         return vk_device_set_lost(&dev->vk, "BoCpuMap failed: 0x%x", kr);
      return vk_errorf(dev, VK_ERROR_MEMORY_MAP_FAILED, "BoCpuMap failed: 0x%x", kr);
   }
   if (!reply.token)
      return vk_device_set_lost(&dev->vk, "BoCpuMap returned no lease token");

   mach_vm_address_t address = (mach_vm_address_t)(uintptr_t)placed_addr;
   mach_vm_size_t length = 0;
   /* IOUserClient::mapClientMemory64 takes the cache mode from THESE flags, not from the descriptor the driver returns, so a plain
    * kIOMapAnywhere would give a cached mapping of memory the GPU reads non-cacheable. Write combine is Normal non-cacheable: the
    * GPU sees CPU writes after a barrier, and memcpy/unaligned stores stay legal (device-memory mappings fault on those). */
   uint32_t options = (placed_addr ? 0 : kIOMapAnywhere) | kIOMapWriteCombineCache;
   kr = IOConnectMapMemory64(dw.conn, reply.token, mach_task_self(), &address, &length, options);
   if (kr != KERN_SUCCESS || !address || length < bo->size) {
      if (kr == KERN_SUCCESS && address) {
         kern_return_t unmap_kr = IOConnectUnmapMemory64(dw.conn, reply.token, mach_task_self(), address);
         if (unmap_kr != KERN_SUCCESS)
            return vk_device_set_lost(&dev->vk, "IOConnectUnmapMemory64 failed: 0x%x", unmap_kr);
      }
      NativeAdrenoAbiBoCpuUnmap undo = {.handle = bo->darwin_handle, .token = reply.token};
      kern_return_t cleanup = dw_call(NativeAdrenoMethodBoCpuUnmap, &undo, sizeof(undo), NULL, 0);
      if (cleanup != KERN_SUCCESS)
         return vk_device_set_lost(&dev->vk, "BoCpuUnmap failed: 0x%x", cleanup);
      if (dw_connection_failed(kr))
         return vk_device_set_lost(&dev->vk, "IOConnectMapMemory64 failed: 0x%x", kr);
      return vk_errorf(dev, VK_ERROR_MEMORY_MAP_FAILED, "IOConnectMapMemory64 failed: 0x%x", kr);
   }

   bo->map = (void *)(uintptr_t)address;
   bo->darwin_token = reply.token;
   /* The mapping belongs to the kernel descriptor; tu_bo_unmap() must not munmap() it. It goes away in bo_finish. */
   bo->never_unmap = true;
   TU_RMV(bo_map, dev, bo);
   return VK_SUCCESS;
}

static void
darwin_bo_allow_dump(struct tu_device *dev, struct tu_bo *bo)
{
}

static void
darwin_bo_set_metadata(struct tu_device *dev, struct tu_bo *bo, void *metadata,
                       uint32_t metadata_size)
{
   if (metadata_size > NativeAdrenoAbiMetadataBytes)
      return;
   NativeAdrenoAbiMetadata req = {.handle = bo->darwin_handle, .bytes = metadata_size};
   memcpy(req.text, metadata, metadata_size);
   dw_call(NativeAdrenoMethodSetMetadata, &req, sizeof(req), NULL, 0);
}

static int
darwin_bo_get_metadata(struct tu_device *dev, struct tu_bo *bo, void *metadata,
                       uint32_t metadata_size)
{
   NativeAdrenoAbiMetadata req = {.handle = bo->darwin_handle,
                                  .bytes = MIN2(metadata_size, NativeAdrenoAbiMetadataBytes)};
   NativeAdrenoAbiMetadata reply = {};
   if (dw_call(NativeAdrenoMethodGetMetadata, &req, sizeof(req), &reply, sizeof(reply)) != KERN_SUCCESS)
      return -1;
   memcpy(metadata, reply.text, MIN2(reply.bytes, metadata_size));
   return 0;
}

/* Waits until every submission made so far has retired, so a freed buffer cannot still be in flight. The kernel also
 * retires completed jobs itself; this only covers the window before the GPU passes the last fence. */
static VkResult
darwin_wait_idle(struct tu_device *dev)
{
   pthread_mutex_lock(&dw.lock);
   uint32_t last = p_atomic_read(&dw.last_fence);
   pthread_mutex_unlock(&dw.lock);
   if (last)
      return dw_wait_fence_locked_free(dev, last, UINT64_MAX);   /* the kernel's hangcheck ends a hang */
   return VK_SUCCESS;
}

static void
darwin_bo_finish(struct tu_device *dev, struct tu_bo *bo)
{
   assert(bo->gem_handle);

   u_rwlock_rdlock(&dev->dma_bo_lock);

   if (!p_atomic_dec_zero(&bo->refcnt)) {
      u_rwlock_rdunlock(&dev->dma_bo_lock);
      return;
   }

   darwin_check_bo_live(bo, false);
   tu_debug_bos_del(dev, bo);
   tu_dump_bo_del(dev, bo);

   if (bo->map && bo->darwin_token)
      TU_RMV(bo_unmap, dev, bo);
   TU_RMV(bo_destroy, dev, bo);

   /* The BO structs live in a sparse array, indexed by handle: zero the entry to mark it free, and before the handle can go back. The
    * sweeps below may cache or free it at once (its fence done), and from then another thread's allocation can take the handle and
    * its entry; zeroed after that, the entry it zeroed was that new, live BO's. Its command streams then read address 0 (the
    * submission refused, the device lost) or, its entry taken again, another BO's (the GPU ran that BO's memory): an Adreno 840 under
    * GFXBench Aztec did both, the CP faulting on addresses no BO had and frames "completing" at 1500 fps. */
   const struct darwin_retired_bo record = {bo->darwin_handle, bo->iova, bo->darwin_alloc_size ? bo->darwin_alloc_size : bo->size,
                                            bo->map, bo->darwin_token, 0, bo->darwin_alloc_size != 0, bo->darwin_read_only};
   memset(bo, 0, sizeof(*bo));

   struct darwin_retire_state *retire = (struct darwin_retire_state *)dev->darwin_retire;
   pthread_mutex_lock(&retire->lock);
   darwin_reap_locked(dev, retire);
   if (retire->count == retire->capacity && retire->failure == VK_SUCCESS) {
      /* The ring grows, its records in order from the head. */
      const unsigned capacity = retire->capacity ? retire->capacity * 2 : 64;
      struct darwin_retired_bo *entries = (struct darwin_retired_bo *)calloc(capacity, sizeof(*entries));
      if (entries) {
         for (unsigned i = 0; i < retire->count; ++i)
            entries[i] = retire->entries[(retire->head + i) % retire->capacity];
         free(retire->entries);
         retire->entries = entries;
         retire->capacity = capacity;
         retire->head = 0;
      }
   }
   if (retire->count < retire->capacity) {
      pthread_mutex_lock(&dw.lock);
      uint32_t fence = p_atomic_read(&dw.last_fence);
      pthread_mutex_unlock(&dw.lock);
      unsigned slot = (retire->head + retire->count) % retire->capacity;
      retire->entries[slot] = record;
      retire->entries[slot].fence = fence;
      ++retire->count;
      ++retire->enqueued;
      darwin_reap_locked(dev, retire);
   } else if (retire->failure == VK_SUCCESS) {
      /* No reusable range is reported on error. The kernel still owns the handle
       * and view; connection teardown must drain them, even if this record cannot fit. */
      retire->failure = vk_device_set_lost(&dev->vk, "deferred BO queue cannot grow; retaining native allocation");
   }
   pthread_mutex_unlock(&retire->lock);

   u_rwlock_rdunlock(&dev->dma_bo_lock);
}

/* ---- submissions ---- */

struct tu_darwin_queue_submit {
   struct util_dynarray commands; /* NativeAdrenoAbiSubmitBuffer */
   struct util_dynarray starts;   /* uint8_t for each command: a kernel submission may begin with it (darwin_entry_sets_thread) */
   unsigned bad;                  /* addresses TU_DARWIN_CHECK_IBS found no live BO for */
};

static void *
darwin_submit_create(struct tu_device *device)
{
   return vk_zalloc(&device->vk.alloc, sizeof(struct tu_darwin_queue_submit), 8,
                    VK_SYSTEM_ALLOCATION_SCOPE_DEVICE);
}

static void
darwin_submit_finish(struct tu_device *device, void *_submit)
{
   struct tu_darwin_queue_submit *submit = (struct tu_darwin_queue_submit *)_submit;
   util_dynarray_fini(&submit->commands);
   util_dynarray_fini(&submit->starts);
   vk_free(&device->vk.alloc, submit);
}

/* The stream's first packet is a CP_THREAD_CONTROL: it names the thread and the concurrent binning state itself, as every
 * command buffer does since a7xx (tu_init_hw). Its later chunks, and the streams queued beside a command buffer (trace, autotune),
 * do not. */
static bool
darwin_entry_sets_thread(const struct tu_cs_entry *entry)
{
   if (!entry->bo->map || entry->size < 2 * sizeof(uint32_t))
      return false;
   const uint32_t *words = (const uint32_t *)((const char *)entry->bo->map + entry->offset);
   return words[0] == pm4_pkt7_hdr(CP_THREAD_CONTROL, 1);
}

static void
darwin_submit_add_entries(struct tu_device *device, void *_submit,
                          struct tu_cs_entry *entries, unsigned num_entries)
{
   struct tu_darwin_queue_submit *submit = (struct tu_darwin_queue_submit *)_submit;
   uint8_t *starts = (uint8_t *)util_dynarray_grow(&submit->starts, uint8_t, num_entries);
   for (unsigned i = 0; i < num_entries; i++)
      starts[i] = i == 0 && darwin_entry_sets_thread(&entries[0]);
   NativeAdrenoAbiSubmitBuffer *cmds = (NativeAdrenoAbiSubmitBuffer *)
      util_dynarray_grow(&submit->commands, NativeAdrenoAbiSubmitBuffer, num_entries);
   for (unsigned i = 0; i < num_entries; i++) {
      cmds[i] = (NativeAdrenoAbiSubmitBuffer) {
         .handle = entries[i].bo->darwin_handle,
         .iova = entries[i].bo->iova + entries[i].offset,
         .bytes = entries[i].size,
      };
   }
   if (darwin_check_mode()) {
      std::lock_guard<std::mutex> guard(dwc_lock);
      std::unordered_set<uint64_t> seen;
      for (unsigned i = 0; i < num_entries; i++) {
         const uint64_t iova = entries[i].bo->iova + entries[i].offset;
         const uint32_t dwords = entries[i].size / 4;
         if (!dwc_find(iova, entries[i].size)) {
            ++submit->bad;
            if (dwc_reported++ < 20)
               mesa_loge("TU_DARWIN_CHECK_IBS: submitted stream 0x%" PRIx64 " (+0x%x) has no live BO", iova, entries[i].size);
         } else if (entries[i].bo->map && seen.insert(iova).second) {
            submit->bad += dwc_scan((const uint32_t *)((const char *)entries[i].bo->map + entries[i].offset), dwords, iova, 0, seen);
         }
      }
   }
}

static void
darwin_submit_add_bind(struct tu_device *device, void *_submit,
                       struct tu_sparse_vma *vma, uint64_t vma_offset,
                       struct tu_bo *bo, uint64_t bo_offset, uint64_t size)
{
   UNREACHABLE("sparse binding is not supported by the NativeAdreno kernel client");
}

/* ---- synchronization: a sync is either signaled, unsignaled, or pending on one kernel fence ---- */

/* Wait-before-signal syncs have no kernel-visible submission yet, so they are represented here until submitted
 * (0 = pending, DARWIN_SYNC_SIGNALED = resolved or completed, 1..UINT32_MAX = ring fence). */
#define DARWIN_SYNC_SIGNALED UINT64_MAX

struct vk_darwin_sync {
   struct vk_sync vk;
   uint64_t fence;
};

static inline int
darwin_cond_timedwait_mono(pthread_cond_t *cond, pthread_mutex_t *mutex, uint64_t abs_timeout_ns)
{
   uint64_t now = os_time_get_nano();
   if (abs_timeout_ns <= now)
      return ETIMEDOUT;
   uint64_t relative = abs_timeout_ns - now;
   const uint64_t max_rel_ns = 3600ull * 1000000000ull;
   if (relative > max_rel_ns)
      relative = max_rel_ns;
   struct timespec rel_ts;
   rel_ts.tv_sec = (time_t)(relative / 1000000000ull);
   rel_ts.tv_nsec = (long)(relative % 1000000000ull);
#ifdef __APPLE__
   return pthread_cond_timedwait_relative_np(cond, mutex, &rel_ts);
#else
   struct timespec abstime;
   clock_gettime(CLOCK_REALTIME, &abstime);
   uint64_t nsec = (uint64_t)abstime.tv_nsec + (uint64_t)rel_ts.tv_nsec;
   abstime.tv_sec += rel_ts.tv_sec + (time_t)(nsec / 1000000000ull);
   abstime.tv_nsec = (long)(nsec % 1000000000ull);
   return pthread_cond_timedwait(cond, mutex, &abstime);
#endif
}

static VkResult
darwin_wait_for_submit_locked(struct tu_device *device, uint64_t abs_timeout_ns)
{
   if (vk_device_is_lost_no_report(&device->vk))
      return VK_ERROR_DEVICE_LOST;
   const uint64_t now = os_time_get_nano();
   uint64_t slice = now > UINT64_MAX - 100000000ull ? UINT64_MAX : now + 100000000ull;
   if (abs_timeout_ns < slice)
      slice = abs_timeout_ns;
   int ret = darwin_cond_timedwait_mono(&device->timeline_cond, &device->submit_mutex, slice);
   if (vk_device_is_lost_no_report(&device->vk))
      return VK_ERROR_DEVICE_LOST;
   if (ret == ETIMEDOUT && abs_timeout_ns != UINT64_MAX && os_time_get_nano() >= abs_timeout_ns)
      return VK_TIMEOUT;
   return VK_SUCCESS;
}

static VkResult
vk_darwin_sync_init(struct vk_device *device, struct vk_sync *sync, uint64_t initial_value)
{
   struct vk_darwin_sync *s = container_of(sync, struct vk_darwin_sync, vk);
   p_atomic_set(&s->fence, initial_value ? DARWIN_SYNC_SIGNALED : 0);
   return VK_SUCCESS;
}

static void
vk_darwin_sync_finish(struct vk_device *device, struct vk_sync *sync)
{
}

static VkResult
vk_darwin_sync_reset(struct vk_device *device, struct vk_sync *sync)
{
   struct vk_darwin_sync *s = container_of(sync, struct vk_darwin_sync, vk);
   p_atomic_set(&s->fence, 0);
   return VK_SUCCESS;
}

static VkResult
vk_darwin_sync_move(struct vk_device *device, struct vk_sync *dst, struct vk_sync *src)
{
   struct vk_darwin_sync *d = container_of(dst, struct vk_darwin_sync, vk);
   struct vk_darwin_sync *s = container_of(src, struct vk_darwin_sync, vk);
   p_atomic_set(&d->fence, p_atomic_read(&s->fence));
   p_atomic_set(&s->fence, 0);
   return VK_SUCCESS;
}

static VkResult
darwin_sync_wait(struct tu_device *device, struct vk_darwin_sync *s, uint64_t abs_timeout_ns)
{
   if (vk_device_is_lost(&device->vk))
      return VK_ERROR_DEVICE_LOST;

   uint64_t f = p_atomic_read(&s->fence);
   if (!f) {
      /* Wait for the sync to resolve to a submission first (no wait-before-signal support in the kernel). */
      if (abs_timeout_ns == 0)
         return VK_TIMEOUT;

      pthread_mutex_lock(&device->submit_mutex);
      while (!(f = p_atomic_read(&s->fence))) {
         VkResult wr = darwin_wait_for_submit_locked(device, abs_timeout_ns);
         if (wr != VK_SUCCESS) {
            pthread_mutex_unlock(&device->submit_mutex);
            return wr;
         }
      }
      pthread_mutex_unlock(&device->submit_mutex);
   }

   if (f == DARWIN_SYNC_SIGNALED)
      return VK_SUCCESS;
   VkResult result = dw_wait_fence_locked_free(device, (uint32_t)f, abs_timeout_ns);
   if (result == VK_SUCCESS)
      p_atomic_cmpxchg(&s->fence, f, DARWIN_SYNC_SIGNALED);
   return result;
}

static VkResult
vk_darwin_sync_wait(struct vk_device *_device, struct vk_sync *sync, uint64_t wait_value,
                    enum vk_sync_wait_flags wait_flags, uint64_t abs_timeout_ns)
{
   struct tu_device *device = container_of(_device, struct tu_device, vk);
   struct vk_darwin_sync *s = container_of(sync, struct vk_darwin_sync, vk);

   if (wait_flags & VK_SYNC_WAIT_PENDING)
      return VK_SUCCESS;

   return darwin_sync_wait(device, s, abs_timeout_ns);
}

/* The watcher releases completion waiters. Preserve the requesting thread's
 * host QoS rather than silently putting this dependency at default priority. */
static int
darwin_start_fence_watcher(pthread_t *thread, void *(*entry)(void *), void *arg)
{
#ifdef __APPLE__
   pthread_attr_t attr;
   if (pthread_attr_init(&attr) != 0)
      return pthread_create(thread, NULL, entry, arg);
   int relative = 0;
   qos_class_t qos = QOS_CLASS_UNSPECIFIED;
   if (pthread_get_qos_class_np(pthread_self(), &qos, &relative) == 0 &&
       qos != QOS_CLASS_UNSPECIFIED)
      (void)pthread_attr_set_qos_class_np(&attr, qos, relative);
   int result = pthread_create(thread, &attr, entry, arg);
   pthread_attr_destroy(&attr);
   return result;
#else
   return pthread_create(thread, NULL, entry, arg);
#endif
}

static void *
darwin_fence_watcher_main(void *arg)
{
   struct darwin_retire_state *retire = (struct darwin_retire_state *)arg;
   struct tu_device *dev = retire->fence_watcher_dev;
   pthread_mutex_lock(&dev->submit_mutex);
   while (!retire->fence_watcher_stop) {
      uint32_t target = retire->fence_watcher_target;
      if (!target || (retire->fence_watcher_has_done &&
                      darwin_fence_within_quarter_ring(retire->fence_watcher_done, target) &&
                      (int32_t)(retire->fence_watcher_done - target) >= 0)) {
         pthread_cond_wait(&retire->fence_watcher_cond, &dev->submit_mutex);
         continue;
      }
      pthread_mutex_unlock(&dev->submit_mutex);
      /* Sleep in kernel on GPU fence interrupt with a 50 ms slice so device teardown joins promptly. */
      uint64_t slice_deadline = os_time_get_nano() + 50000000ull;
      bool aged_out = false;
      VkResult res = dw_wait_fence_locked_free(dev, target, slice_deadline, &aged_out);
      pthread_mutex_lock(&dev->submit_mutex);
      if (res == VK_SUCCESS) {
         if (aged_out) {
            retire->fence_watcher_aged_seq++;
         } else if (!retire->fence_watcher_has_done ||
                    !darwin_fence_within_quarter_ring(target, retire->fence_watcher_done) ||
                    (int32_t)(target - retire->fence_watcher_done) > 0) {
            retire->fence_watcher_done = target;
            retire->fence_watcher_has_done = true;
         }
         retire->fence_watcher_error = VK_SUCCESS;
         if (retire->fence_watcher_target == target)
            retire->fence_watcher_target = 0;
         retire->timeline_seq++;
         pthread_cond_broadcast(&dev->timeline_cond);
      } else if (res != VK_TIMEOUT) {
         /* Keep the watcher alive until device teardown so fence_watcher_started stays accurate
          * and future waits never strand; propagate the error immediately to waiting callers. */
         retire->fence_watcher_error = res;
         retire->fence_watcher_target = 0;
         retire->timeline_seq++;
         pthread_cond_broadcast(&dev->timeline_cond);
      }
   }
   pthread_mutex_unlock(&dev->submit_mutex);
   return NULL;
}

static VkResult (*darwin_timeline_signal_orig)(struct vk_device *, struct vk_sync *, uint64_t);
static VkResult (*darwin_timeline_wait_orig)(struct vk_device *, struct vk_sync *, uint64_t,
                                             enum vk_sync_wait_flags, uint64_t);

static void
vk_darwin_timeline_notify(struct vk_device *_device)
{
   struct tu_device *dev = container_of(_device, struct tu_device, vk);
   pthread_mutex_lock(&dev->submit_mutex);
   struct darwin_retire_state *retire = (struct darwin_retire_state *)dev->darwin_retire;
   if (retire)
      retire->timeline_seq++;
   pthread_cond_broadcast(&dev->timeline_cond);
   pthread_mutex_unlock(&dev->submit_mutex);
}

static VkResult
vk_darwin_timeline_signal(struct vk_device *_device, struct vk_sync *sync, uint64_t value)
{
   VkResult res = darwin_timeline_signal_orig(_device, sync, value);
   if (res == VK_SUCCESS)
      vk_darwin_timeline_notify(_device);
   return res;
}

static VkResult
vk_darwin_timeline_wait_many(struct vk_device *_device, uint32_t wait_count,
                             const struct vk_sync_wait *waits,
                             enum vk_sync_wait_flags wait_flags, uint64_t abs_timeout_ns)
{
   struct tu_device *device = container_of(_device, struct tu_device, vk);
   struct darwin_retire_state *retire = (struct darwin_retire_state *)device->darwin_retire;

   if (!(wait_flags & VK_SYNC_WAIT_ANY) || wait_count <= 1 || !retire) {
      for (uint32_t i = 0; i < wait_count; i++) {
         VkResult result = darwin_timeline_wait_orig(_device, waits[i].sync, waits[i].wait_value,
                                                     (enum vk_sync_wait_flags)(wait_flags & ~VK_SYNC_WAIT_ANY), abs_timeout_ns);
         if (result != VK_SUCCESS)
            return result;
      }
      return VK_SUCCESS;
   }

   bool first_pass = true;
   uint64_t last_aged_seq = 0;
   for (;;) {
      if (vk_device_is_lost(_device))
         return VK_ERROR_DEVICE_LOST;

      pthread_mutex_lock(&device->submit_mutex);
      uint64_t seq = retire->timeline_seq;
      bool has_done = retire->fence_watcher_has_done;
      uint32_t done_fence = retire->fence_watcher_done;
      uint64_t aged_seq = retire->fence_watcher_aged_seq;
      pthread_mutex_unlock(&device->submit_mutex);
      bool check_aged = first_pass || (aged_seq != last_aged_seq);
      last_aged_seq = aged_seq;
      first_pass = false;

      bool has_fence = false;
      bool has_unsubmitted = false;
      uint32_t min_fence = 0;
      uint32_t fence_wait_index = 0;

      for (uint32_t i = 0; i < wait_count; i++) {
         if (waits[i].wait_value == 0)
            return VK_SUCCESS;
         struct vk_sync_timeline *tl = vk_sync_as_timeline(waits[i].sync);
         if (!tl) {
            VkResult r = darwin_timeline_wait_orig(_device, waits[i].sync, waits[i].wait_value,
                                                   (enum vk_sync_wait_flags)(wait_flags & ~VK_SYNC_WAIT_ANY), 0);
            if (r != VK_TIMEOUT)
               return r;
            has_unsubmitted = true;
            continue;
         }
         struct vk_sync_timeline_state *state = tl->state;
         bool ready_now = false;
         bool check_fence_now = false;
         bool found_fence = false;
         uint32_t found_fence_val = 0;

         mtx_lock(&state->mutex);
         if (state->highest_past >= waits[i].wait_value) {
            ready_now = true;
         } else if ((wait_flags & VK_SYNC_WAIT_PENDING) &&
                    state->highest_pending >= waits[i].wait_value) {
            ready_now = true;
         } else {
            bool matched = false;
            bool blocked_unsubmitted = false;
            bool need_fence = false;
            bool skewed_points = false;
            uint32_t max_fence = 0;
            list_for_each_entry(struct vk_sync_timeline_point, pt, &state->pending_points, link) {
               struct vk_darwin_sync *s = container_of(&pt->sync, struct vk_darwin_sync, vk);
               uint64_t f = p_atomic_read(&s->fence);
               if (!f) {
                  blocked_unsubmitted = true;
               } else if (f != DARWIN_SYNC_SIGNALED) {
                  uint32_t sf = (uint32_t)f;
                  bool quarter_skew = need_fence && !darwin_fence_within_quarter_ring(sf, max_fence);
                  if (quarter_skew)
                     skewed_points = true;
                  if (!need_fence || quarter_skew || (int32_t)(sf - max_fence) > 0) {
                     max_fence = sf;
                     need_fence = true;
                  }
               }
               if (pt->value >= waits[i].wait_value) {
                  matched = true;
                  break;
               }
            }
            if (!matched || blocked_unsubmitted) {
               has_unsubmitted = true;
            } else if (!need_fence) {
               check_fence_now = true;
            } else {
               found_fence = true;
               found_fence_val = max_fence;
               if (check_aged || skewed_points ||
                   (has_done && (!darwin_fence_within_quarter_ring(done_fence, found_fence_val) ||
                                 (int32_t)(done_fence - found_fence_val) >= 0)) ||
                   (has_fence && !darwin_fence_within_quarter_ring(found_fence_val, min_fence)))
                  check_fence_now = true;
            }
         }
         mtx_unlock(&state->mutex);

         if (ready_now)
            return VK_SUCCESS;
         if (found_fence && has_fence &&
             !darwin_fence_within_quarter_ring(found_fence_val, min_fence)) {
            VkResult mr = darwin_timeline_wait_orig(_device, waits[fence_wait_index].sync,
                                                    waits[fence_wait_index].wait_value,
                                                    (enum vk_sync_wait_flags)(wait_flags & ~VK_SYNC_WAIT_ANY), 0);
            if (mr != VK_TIMEOUT)
               return mr;
         }
         if (check_fence_now) {
            VkResult r = darwin_timeline_wait_orig(_device, waits[i].sync, waits[i].wait_value,
                                                   (enum vk_sync_wait_flags)(wait_flags & ~VK_SYNC_WAIT_ANY), 0);
            if (r != VK_TIMEOUT)
               return r;
            if (has_done &&
                (!darwin_fence_within_quarter_ring(done_fence, found_fence_val) ||
                 (int32_t)(done_fence - found_fence_val) >= 0)) {
               /* Zero-timeout query proved found_fence_val is still in flight; done_fence wrapped past 2^30. */
               pthread_mutex_lock(&device->submit_mutex);
               if (retire->fence_watcher_has_done &&
                   (!darwin_fence_within_quarter_ring(retire->fence_watcher_done, found_fence_val) ||
                    (int32_t)(retire->fence_watcher_done - found_fence_val) >= 0))
                  retire->fence_watcher_has_done = false;
               pthread_mutex_unlock(&device->submit_mutex);
               has_done = false;
            }
         }
         if (found_fence &&
             (!has_fence ||
              (darwin_fence_within_quarter_ring(found_fence_val, min_fence) &&
               (int32_t)(found_fence_val - min_fence) < 0))) {
            has_fence = true;
            min_fence = found_fence_val;
            fence_wait_index = i;
         }
      }

      if (abs_timeout_ns == 0) {
         if (has_fence) {
            VkResult r = darwin_timeline_wait_orig(_device, waits[fence_wait_index].sync,
                                                   waits[fence_wait_index].wait_value,
                                                   (enum vk_sync_wait_flags)(wait_flags & ~VK_SYNC_WAIT_ANY), 0);
            if (r != VK_TIMEOUT)
               return r;
         }
         return VK_TIMEOUT;
      }

      if (abs_timeout_ns != UINT64_MAX && os_time_get_nano() >= abs_timeout_ns)
         return VK_TIMEOUT;

      if (has_fence && !has_unsubmitted) {
         bool aged_out = false;
         VkResult r = dw_wait_fence_locked_free(device, min_fence, abs_timeout_ns, &aged_out);
         if (r == VK_SUCCESS) {
            pthread_mutex_lock(&device->submit_mutex);
            if (!aged_out &&
                (!retire->fence_watcher_has_done ||
                 !darwin_fence_within_quarter_ring(min_fence, retire->fence_watcher_done) ||
                 (int32_t)(min_fence - retire->fence_watcher_done) > 0)) {
               retire->fence_watcher_done = min_fence;
               retire->fence_watcher_has_done = true;
            }
            pthread_mutex_unlock(&device->submit_mutex);
            VkResult tr = darwin_timeline_wait_orig(_device, waits[fence_wait_index].sync,
                                                    waits[fence_wait_index].wait_value,
                                                    (enum vk_sync_wait_flags)(wait_flags & ~VK_SYNC_WAIT_ANY), 0);
            if (tr != VK_TIMEOUT)
               return tr;
            continue;
         }
         return r;
      }

      pthread_mutex_lock(&device->submit_mutex);
      if (retire->timeline_seq != seq) {
         pthread_mutex_unlock(&device->submit_mutex);
         continue;
      }
      if (has_fence) {
         if (retire->fence_watcher_error != VK_SUCCESS) {
            VkResult watcher_err = retire->fence_watcher_error;
            retire->fence_watcher_error = VK_SUCCESS;
            pthread_mutex_unlock(&device->submit_mutex);
            VkResult r = darwin_timeline_wait_orig(_device, waits[fence_wait_index].sync,
                                                   waits[fence_wait_index].wait_value,
                                                   (enum vk_sync_wait_flags)(wait_flags & ~VK_SYNC_WAIT_ANY), 0);
            return r != VK_TIMEOUT ? r : watcher_err;
         }
         bool probe_min =
            (retire->fence_watcher_has_done &&
             (!darwin_fence_within_quarter_ring(retire->fence_watcher_done, min_fence) ||
              (int32_t)(retire->fence_watcher_done - min_fence) >= 0)) ||
            (retire->fence_watcher_target &&
             !darwin_fence_within_quarter_ring(min_fence, retire->fence_watcher_target));
         if (probe_min) {
            pthread_mutex_unlock(&device->submit_mutex);
            VkResult r = darwin_timeline_wait_orig(_device, waits[fence_wait_index].sync,
                                                   waits[fence_wait_index].wait_value,
                                                   (enum vk_sync_wait_flags)(wait_flags & ~VK_SYNC_WAIT_ANY), 0);
            if (r != VK_TIMEOUT)
               return r;
            pthread_mutex_lock(&device->submit_mutex);
            if (retire->fence_watcher_has_done &&
                (!darwin_fence_within_quarter_ring(retire->fence_watcher_done, min_fence) ||
                 (int32_t)(retire->fence_watcher_done - min_fence) >= 0))
               retire->fence_watcher_has_done = false;
         }
         if (!retire->fence_watcher_started && !retire->fence_watcher_stop) {
            if (darwin_start_fence_watcher(&retire->fence_watcher_thread,
                                           darwin_fence_watcher_main, retire) == 0)
               retire->fence_watcher_started = true;
         }
         if (retire->fence_watcher_started) {
            if (!retire->fence_watcher_target ||
                !darwin_fence_within_quarter_ring(min_fence, retire->fence_watcher_target) ||
                (int32_t)(min_fence - retire->fence_watcher_target) < 0) {
               retire->fence_watcher_target = min_fence;
               pthread_cond_signal(&retire->fence_watcher_cond);
            }
         } else {
            /* Fallback if thread creation failed: wait one short interrupt-backed slice. */
            pthread_mutex_unlock(&device->submit_mutex);
            uint64_t slice = os_time_get_nano() + 1000000ull;
            if (abs_timeout_ns < slice)
               slice = abs_timeout_ns;
            VkResult r = dw_wait_fence_locked_free(device, min_fence, slice);
            if (r != VK_SUCCESS && r != VK_TIMEOUT)
               return r;
            continue;
         }
      }
      VkResult wr = darwin_wait_for_submit_locked(device, abs_timeout_ns);
      pthread_mutex_unlock(&device->submit_mutex);
      if (wr == VK_ERROR_DEVICE_LOST)
         return wr;
      if (wr == VK_TIMEOUT) {
         /* Re-check once after timeout in case the fence finished right at the deadline. */
         if (has_fence) {
            VkResult r = darwin_timeline_wait_orig(_device, waits[fence_wait_index].sync,
                                                   waits[fence_wait_index].wait_value,
                                                   (enum vk_sync_wait_flags)(wait_flags & ~VK_SYNC_WAIT_ANY), 0);
            if (r != VK_TIMEOUT)
               return r;
         }
         return VK_TIMEOUT;
      }
   }
}

static VkResult
vk_darwin_sync_wait_many(struct vk_device *_device, uint32_t wait_count,
                         const struct vk_sync_wait *waits,
                         enum vk_sync_wait_flags wait_flags, uint64_t abs_timeout_ns)
{
   struct tu_device *device = container_of(_device, struct tu_device, vk);

   if (wait_flags & VK_SYNC_WAIT_PENDING)
      return VK_SUCCESS;

   if ((wait_flags & VK_SYNC_WAIT_ANY) && wait_count > 1) {
      bool first_pass = true;
      for (;;) {
         if (vk_device_is_lost_no_report(_device))
            return VK_ERROR_DEVICE_LOST;
         bool all_fences = true;
         uint32_t min_fence = 0;
         uint32_t min_idx = 0;
         bool have_min = false;
         for (uint32_t i = 0; i < wait_count; i++) {
            struct vk_darwin_sync *s = container_of(waits[i].sync, struct vk_darwin_sync, vk);
            uint64_t f = p_atomic_read(&s->fence);
            if (f == DARWIN_SYNC_SIGNALED)
               return VK_SUCCESS;
            if (f) {
               uint32_t sf = (uint32_t)f;
               bool skew = have_min && !darwin_fence_within_quarter_ring(sf, min_fence);
               if (skew) {
                  struct vk_darwin_sync *ms =
                     container_of(waits[min_idx].sync, struct vk_darwin_sync, vk);
                  VkResult mr = darwin_sync_wait(device, ms, 0);
                  if (mr != VK_TIMEOUT)
                     return mr;
               }
               if (first_pass || skew) {
                  VkResult sr = darwin_sync_wait(device, s, 0);
                  if (sr != VK_TIMEOUT)
                     return sr;
               }
               if (!have_min ||
                   (darwin_fence_within_quarter_ring(sf, min_fence) &&
                    (int32_t)(sf - min_fence) < 0)) {
                  min_fence = sf;
                  min_idx = i;
                  have_min = true;
               }
            } else {
               all_fences = false;
            }
         }
         first_pass = false;
         if (all_fences && have_min) {
            VkResult r = dw_wait_fence_locked_free(device, min_fence, abs_timeout_ns);
            if (r == VK_SUCCESS) {
               for (uint32_t i = 0; i < wait_count; i++) {
                  struct vk_darwin_sync *s = container_of(waits[i].sync, struct vk_darwin_sync, vk);
                  p_atomic_cmpxchg(&s->fence, (uint64_t)min_fence, DARWIN_SYNC_SIGNALED);
               }
            }
            return r;
         }
         if (have_min) {
            VkResult r = dw_wait_fence_locked_free(device, min_fence, 0);
            if (r == VK_SUCCESS) {
               for (uint32_t i = 0; i < wait_count; i++) {
                  struct vk_darwin_sync *s = container_of(waits[i].sync, struct vk_darwin_sync, vk);
                  p_atomic_cmpxchg(&s->fence, (uint64_t)min_fence, DARWIN_SYNC_SIGNALED);
               }
               return VK_SUCCESS;
            }
            if (r != VK_TIMEOUT)
               return r;
         }
         if (abs_timeout_ns == 0 ||
             (abs_timeout_ns != UINT64_MAX && os_time_get_nano() >= abs_timeout_ns))
            return VK_TIMEOUT;
         usleep(200);
      }
   }

   for (uint32_t i = 0; i < wait_count; i++) {
      struct vk_darwin_sync *s = container_of(waits[i].sync, struct vk_darwin_sync, vk);
      VkResult result = darwin_sync_wait(device, s, abs_timeout_ns);
      if (result != VK_SUCCESS)
         return result;
   }
   return VK_SUCCESS;
}

const struct vk_sync_type vk_darwin_sync_type = {
   .size = sizeof(struct vk_darwin_sync),
   .features = (enum vk_sync_features)
               (VK_SYNC_FEATURE_BINARY |
                VK_SYNC_FEATURE_GPU_WAIT |
                VK_SYNC_FEATURE_GPU_MULTI_WAIT |
                VK_SYNC_FEATURE_CPU_WAIT |
                VK_SYNC_FEATURE_CPU_RESET |
                VK_SYNC_FEATURE_WAIT_ANY |
                VK_SYNC_FEATURE_WAIT_PENDING),
   .init = vk_darwin_sync_init,
   .finish = vk_darwin_sync_finish,
   .reset = vk_darwin_sync_reset,
   .move = vk_darwin_sync_move,
   .wait = vk_darwin_sync_wait,
   .wait_many = vk_darwin_sync_wait_many,
};

static void
darwin_note_fence(uint32_t fence)
{
   if (!fence)
      return;
   unsigned kept = 0;
   for (unsigned i = 0; i < dw.inflight_count; ++i) {
      uint32_t inf = dw.inflight[i];
      if (inf && inf != fence && (uint32_t)(fence - inf) < 0x40000000u)
         dw.inflight[kept++] = inf;
   }
   dw.inflight_count = kept;
   if (dw.inflight_count == ARRAY_SIZE(dw.inflight)) {
      memmove(dw.inflight, dw.inflight + 1, 7 * sizeof(dw.inflight[0]));
      dw.inflight_count = 7;
   }
   dw.inflight[dw.inflight_count++] = fence;
   for (unsigned i = 0; i < dw.queue_count; ++i) {
      struct tu_queue *q = dw.queues[i];
      uint32_t qf_val = (uint32_t)p_atomic_read(&q->fence);
      if (qf_val && (uint32_t)(fence - qf_val) >= 0x40000000u)
         p_atomic_cmpxchg(&q->fence, (int)qf_val, 0);
   }
   p_atomic_set(&dw.last_fence, fence);
   p_atomic_inc(&dw.submitted);
}

/* One kernel submission of up to NativeAdrenoAbiMaxBuffers indirect buffers; while the kernel's ring has no room (kIOReturnBusy, as msm
 * waits for ring space) it waits for this client's oldest job, or yields when none is in flight. */
static VkResult
darwin_submit_chunk(struct tu_queue *queue, const NativeAdrenoAbiSubmitBuffer *entries,
                    unsigned count, uint32_t *fence)
{
   struct tu_device *dev = queue->device;
   NativeAdrenoAbiSubmit req = {};
   req.buffer_count = count;
   req.queue = 0;
   for (unsigned i = 0; i < count; i++)
      req.buffers[i] = entries[i];

#if defined(__aarch64__)
   /* The command streams are CPU writes into write-combined BO views (the native kernel's BOs are not IO-coherent), and the thread
    * that recorded them may have run on another core: drain this core's write buffer before the kernel kicks the CP (the OnePlus
    * 13T's fix D1 on the same A830; tu_EndCommandBuffer drains the recording core's). */
   __asm__ volatile("dsb sy" ::: "memory");
#endif
   for (;;) {
      NativeAdrenoAbiSubmitReply reply = {};
      kern_return_t kr = dw_call(NativeAdrenoMethodSubmit, &req, sizeof(req), &reply, sizeof(reply));
      if (kr == KERN_SUCCESS) {
         if (!reply.fence || reply.fence > UINT32_MAX)
            return vk_device_set_lost(&dev->vk, "submit returned an invalid fence");
         *fence = (uint32_t)reply.fence;
         return VK_SUCCESS;
      }
      if (kr != kIOReturnBusy)
         return vk_device_set_lost(&dev->vk, "submit failed: 0x%x", kr);

      pthread_mutex_lock(&dw.lock);
      uint32_t oldest = dw.inflight_count ? dw.inflight[0] : 0;
      pthread_mutex_unlock(&dw.lock);
      if (!oldest)
         sched_yield();
      else if (dw_wait_fence_locked_free(dev, oldest, UINT64_MAX) != VK_SUCCESS)
         return vk_device_set_lost(&dev->vk, "submit: waiting for ring space failed");
   }
}

static VkResult
darwin_queue_submit(struct tu_queue *queue, void *_submit,
                    struct vk_sync_wait *waits, uint32_t wait_count,
                    struct vk_sync_signal *signals, uint32_t signal_count,
                    struct tu_u_trace_submission_data *u_trace_submission_data)
{
   struct tu_darwin_queue_submit *submit = (struct tu_darwin_queue_submit *)_submit;
   struct tu_device *dev = queue->device;

   if (submit->bad && darwin_check_mode() >= 2)
      return vk_device_set_lost(&dev->vk, "TU_DARWIN_CHECK_IBS: %u addresses of the submission have no live BO", submit->bad);

   /* Every client submits to the kernel's one ring, which runs jobs in order, and each job's prologue flushes and invalidates the GPU
    * caches and waits for idle (NativeAdrenoRing::emitPrologue) before its buffers run. A wait on a sync already resolved to a ring
    * fence is therefore met by the ring itself, as msm_gem_submit() skips fences of the submitting ring's own context: the CPU does
    * not wait for that work to complete. A sync not yet resolved (wait-before-signal) is waited for until it is submitted, never for
    * its completion. */
   for (uint32_t i = 0; i < wait_count; i++) {
      struct vk_darwin_sync *s = container_of(waits[i].sync, struct vk_darwin_sync, vk);
      /* tu_queue_submit() holds submit_mutex here (tu_queue.cc), which the wait releases while it sleeps. */
      while (!p_atomic_read(&s->fence)) {
         VkResult wr = darwin_wait_for_submit_locked(dev, UINT64_MAX);
         if (wr == VK_ERROR_DEVICE_LOST)
            return wr;
      }
   }

   uint32_t fence = 0;
   const unsigned total = util_dynarray_num_elements(&submit->commands, NativeAdrenoAbiSubmitBuffer);
   if (total) {
      const NativeAdrenoAbiSubmitBuffer *all =
         util_dynarray_element(&submit->commands, NativeAdrenoAbiSubmitBuffer, 0);
      const uint8_t *starts = util_dynarray_element(&submit->starts, uint8_t, 0);
      for (unsigned at = 0, count; at < total; at += count) {
         count = MIN2(total - at, (unsigned)NativeAdrenoAbiMaxBuffers);
         /* More buffers than one kernel submission takes: it ends where the next buffer begins a command buffer, never inside
          * one. Between two submissions the kernel's ring commands name both threads again with concurrent binning on
          * (CP_THREAD_CONTROL BOTH, no CONCURRENT_BIN_DISABLE), and another context's work may run. A command buffer's later
          * chunk begun there is executed by BV as well as BR, until its next thread control: BV, with nothing set up for it,
          * stops for good at the first cache event or blit, and BR waits for it at that thread control ("GPU hang detected",
          * an Adreno 840 at 5 to 10 % of the starts of a guest's compositor, whose first frames submit a few hundred buffers
          * at once: every one of 13 KGSL snapshots of it has a submission of exactly 128 buffers, the last a full chunk,
          * before the stuck one). */
         if (at + count < total) {
            unsigned end = at + count;
            while (end > at && !starts[end])
               end--;
            if (end > at) {
               count = end - at;
            } else {
               static bool warned;
               if (!warned) {
                  warned = true;
                  mesa_logw("darwin: %u command buffers' streams with no beginning among them: a kernel submission ends inside one",
                            count);
               }
            }
         }
         uint32_t chunk_fence = 0;
         VkResult result = darwin_submit_chunk(queue, all + at, count, &chunk_fence);
         if (result != VK_SUCCESS)
            return result;
         pthread_mutex_lock(&dw.lock);
         darwin_note_fence(chunk_fence);
         pthread_mutex_unlock(&dw.lock);
         fence = chunk_fence;
      }
      p_atomic_set(&queue->fence, fence);
   } else {
      /* Nothing to run: the signals resolve with the last earlier submission. */
      fence = (uint32_t)p_atomic_read(&queue->fence);
   }

   for (uint32_t i = 0; i < signal_count; i++) {
      struct vk_darwin_sync *s = container_of(signals[i].sync, struct vk_darwin_sync, vk);
      p_atomic_set(&s->fence, fence ? fence : DARWIN_SYNC_SIGNALED);
   }
   if (dev->darwin_retire)
      ((struct darwin_retire_state *)dev->darwin_retire)->timeline_seq++;
   pthread_cond_broadcast(&dev->timeline_cond);

   if (u_trace_submission_data)
      u_trace_submission_data->gpu_ts_offset = 0;
   return VK_SUCCESS;
}

/* ---- device ---- */

static VkResult
darwin_device_init(struct tu_device *dev)
{
   dev->fd = -1;
   /* The process's connection: opened again after the enumeration probe closed its own, or the one another device of this process
    * holds (the next generation of a device a GPU recovery lost). */
   VkResult taken = dw_take_connection(dev->physical_device->instance);
   if (taken != VK_SUCCESS)
      return taken;
   /* The context losses the connection counted before this device (the kernel counts nothing else there, page faults and recovered
    * hangs included): only a later one loses it, as msm_device_init reads MSM_PARAM_FAULTS for its own context. */
   NativeAdrenoAbiStatus status = {};
   if (dw_call(NativeAdrenoMethodGetStatus, NULL, 0, &status, sizeof(status)) == KERN_SUCCESS)
      dev->fault_count = status.faults;
   /* This connection may sit in another slot than the probe's, with another GPU window (the probe's slot still going away, another
    * process opening in between): the kernel refuses every BoMap outside the window GetDeviceInfo just gave this connection
    * (BadArgument), so the device's addresses come from that window, not the probe's. The VA heap is seeded at the first allocation. */
   if (dw.info.va_size &&
       (dw.info.va_start != dev->physical_device->va_start || dw.info.va_size != dev->physical_device->va_size)) {
      mesa_loge("NativeAdreno: this device's GPU window is %#llx + %#llx, the enumeration probe's was %#llx + %#llx (another slot); "
                "the device takes its own", (unsigned long long)dw.info.va_start, (unsigned long long)dw.info.va_size,
                (unsigned long long)dev->physical_device->va_start, (unsigned long long)dev->physical_device->va_size);
      dev->physical_device->va_start = dw.info.va_start;
      dev->physical_device->va_size = dw.info.va_size;
   }
   /* The per-object limit follows the window (darwin_object_limit): the device's own connection's, as above. */
   if (darwin_object_limit() != dev->physical_device->max_bo_size) {
      mesa_loge("NativeAdreno: this device's per-object limit is %llu MiB, the enumeration probe's was %llu MiB; the device takes its own",
                (unsigned long long)(darwin_object_limit() >> 20), (unsigned long long)(dev->physical_device->max_bo_size >> 20));
      dev->physical_device->max_bo_size = darwin_object_limit();
   }
   darwin_limits_device = dev->physical_device;
   /* tu_CreateDevice makes the device's VMA heap after this call, from the physical device's window set above. */
   struct darwin_retire_state *retire = (struct darwin_retire_state *)
      vk_zalloc(&dev->vk.alloc, sizeof(*retire), 8, VK_SYSTEM_ALLOCATION_SCOPE_DEVICE);
   if (!retire) {
      dw_put_connection();
      return vk_error(dev, VK_ERROR_OUT_OF_HOST_MEMORY);
   }
   if (pthread_mutex_init(&retire->lock, NULL)) {
      vk_free(&dev->vk.alloc, retire);
      dw_put_connection();
      return vk_error(dev, VK_ERROR_INITIALIZATION_FAILED);
   }
   if (pthread_cond_init(&retire->fence_watcher_cond, NULL)) {
      pthread_mutex_destroy(&retire->lock);
      vk_free(&dev->vk.alloc, retire);
      dw_put_connection();
      return vk_error(dev, VK_ERROR_INITIALIZATION_FAILED);
   }
   retire->fence_watcher_dev = dev;
   dev->darwin_retire = retire;
   darwin_stats_state = retire;
   darwin_watch_memory_pressure();
   retire->pressure_seen = p_atomic_read(&darwin_memory_pressure);
   /* 0009: the idle trim's timer, never armed until something is cached or waits for its fence (darwin_trim_arm). Without it (no
    * queue or source) the cache only ages at allocations, as before plus the age. */
   retire->dev = dev;
   retire->trim_queue = dispatch_queue_create("org.erhai.sm8750.gpu-trim", DISPATCH_QUEUE_SERIAL);
   if (retire->trim_queue)
      retire->trim_timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, retire->trim_queue);
   if (retire->trim_timer) {
      dispatch_set_context(retire->trim_timer, retire);
      dispatch_source_set_event_handler_f(retire->trim_timer, darwin_trim_fire);
      dispatch_source_set_timer(retire->trim_timer, DISPATCH_TIME_FOREVER, DISPATCH_TIME_FOREVER, 0);
      dispatch_activate(retire->trim_timer);
      pthread_mutex_lock(&darwin_devices_lock);
      for (unsigned i = 0; i < ARRAY_SIZE(darwin_devices); ++i)
         if (!darwin_devices[i]) {
            darwin_devices[i] = retire;
            break;
         }
      pthread_mutex_unlock(&darwin_devices_lock);
   }
   return VK_SUCCESS;
}

/* 0009: the idle trim stops before anything it uses goes: out of the device list, the source cancelled, a handler that runs waited for. */
static void
darwin_trim_stop(struct darwin_retire_state *retire)
{
   if (!retire->trim_timer)
      return;
   pthread_mutex_lock(&darwin_devices_lock);
   for (unsigned i = 0; i < ARRAY_SIZE(darwin_devices); ++i)
      if (darwin_devices[i] == retire)
         darwin_devices[i] = NULL;
   pthread_mutex_unlock(&darwin_devices_lock);
   dispatch_source_cancel(retire->trim_timer);
   dispatch_sync_f(retire->trim_queue, NULL, [](void *) {});
   dispatch_release(retire->trim_timer);
   retire->trim_timer = NULL;
}

/* A device that finishes while another device of the process keeps the connection gives back what it still holds in the kernel,
 * which the connection's close took before: its freed BOs waiting for their fence and its cached ones, each with its GPU range. The
 * fences are waited for first, bounded (after a GPU recovery the kernel completed every one; a hang ends in the kernel's watchdog). A
 * BO the kernel still refuses stays with the connection until it closes. */
static void
darwin_release_all(struct tu_device *dev, struct darwin_retire_state *retire)
{
   pthread_mutex_lock(&dw.lock);
   const uint32_t last = p_atomic_read(&dw.last_fence);
   pthread_mutex_unlock(&dw.lock);
   if (last && retire->count)
      dw_wait_fence_raw(dev, last, os_time_get_nano() + 5000000000ull);
   pthread_mutex_lock(&retire->lock);
   darwin_reap_locked(dev, retire);
   darwin_cache_flush(dev, retire);
   const unsigned left = retire->count + retire->cache_count;
   pthread_mutex_unlock(&retire->lock);
   if (left)
      mesa_loge("NativeAdreno: %u BOs of a finished device stay in the kernel until the process's connection closes", left);
}

static void
darwin_device_finish(struct tu_device *dev)
{
   struct darwin_retire_state *retire = (struct darwin_retire_state *)dev->darwin_retire;
   if (retire) {   /* 0009: before the connection closes (the handler calls the kernel) */
      pthread_mutex_lock(&dev->submit_mutex);
      bool join_watcher = retire->fence_watcher_started;
      retire->fence_watcher_stop = true;
      pthread_cond_broadcast(&retire->fence_watcher_cond);
      pthread_mutex_unlock(&dev->submit_mutex);
      if (join_watcher)
         pthread_join(retire->fence_watcher_thread, NULL);
      pthread_cond_destroy(&retire->fence_watcher_cond);
      darwin_trim_stop(retire);
      if (retire->trim_queue)
         dispatch_release(retire->trim_queue);
      retire->trim_queue = NULL;
   }
   /* The last device's close makes the kernel drain the GPU and free every object of the connection; under another device's use
    * this one's objects go back by themselves first. */
   pthread_mutex_lock(&darwin_conn_lock);
   const bool shared = dw.users > 1;
   pthread_mutex_unlock(&darwin_conn_lock);
   if (retire && shared)
      darwin_release_all(dev, retire);
   dw_put_connection();
   if (retire) {
      /* Some CreateDevice failure paths already destroyed the VMA heap/mutex.
       * Never return ranges here: they are either gone or about to be destroyed. */
      if (debug_get_bool_option("TU_DARWIN_RETIRE_TRACE", false))
         mesa_logi("darwin BO retirement: enqueued=%llu reaped=%llu pending-at-close=%u pressure=%llu",
                   (unsigned long long)retire->enqueued, (unsigned long long)retire->reaped,
                   retire->count, (unsigned long long)retire->pressure_waits);
      if (retire->cache_stats.lookups)
         darwin_cache_log(retire);
      if (darwin_stats_state == retire)
         darwin_stats_state = NULL;
      pthread_mutex_destroy(&retire->lock);
      free(retire->entries);
      free(retire->cache);
      vk_free(&dev->vk.alloc, retire);
      dev->darwin_retire = NULL;
   }
}

static int
darwin_device_get_gpu_timestamp(struct tu_device *dev, uint64_t *ts)
{
   NativeAdrenoAbiTimestamp reply = {};
   if (dw_call(NativeAdrenoMethodGetTimestamp, NULL, 0, &reply, sizeof(reply)) != KERN_SUCCESS)
      return -1;
   *ts = reply.ticks;
   return 0;
}

static int
darwin_device_get_suspend_count(struct tu_device *dev, uint64_t *suspend_count)
{
   NativeAdrenoAbiStatus reply = {};
   if (dw_call(NativeAdrenoMethodGetStatus, NULL, 0, &reply, sizeof(reply)) != KERN_SUCCESS)
      *suspend_count = 0;
   else
      *suspend_count = reply.suspends;
   return 0;
}

static VkResult
darwin_device_check_status(struct tu_device *device)
{
   if (vk_device_is_lost(&device->vk))
      return VK_ERROR_DEVICE_LOST;
   NativeAdrenoAbiStatus reply = {};
   kern_return_t kr = dw_call(NativeAdrenoMethodGetStatus, NULL, 0, &reply, sizeof(reply));
   if (kr == kIOReturnUnsupported)
      return VK_SUCCESS; /* counters not attached in this kernel */
   if (kr != KERN_SUCCESS)
      return vk_device_set_lost(&device->vk, "error getting GPU status: 0x%x", kr);
   if (reply.faults != device->fault_count)
      return vk_device_set_lost(&device->vk, "the GPU lost this connection's context");
   return VK_SUCCESS;
}

/* Lazily allocated memory only (has_lazy_bos; no sparse resources): the memory's GPU address at once, its BO made there by the first
 * pass that needs it (darwin_bo_init's lazy_vma), as the msm backend's set-IOVA path does. DroidVM: a memoryless texture -- a
 * transient attachment, which Metal keeps in tile memory -- took memory of its own, wired guest pages, though a pass that renders in
 * GMEM never touches it: the render server's memoryless targets held 45 MiB, the wallpaper's 4x MSAA ones 32. */
static VkResult
darwin_sparse_vma_init(struct tu_device *dev, struct vk_object_base *base,
                       struct tu_sparse_vma *out_vma, uint64_t *out_iova,
                       enum tu_sparse_vma_flags flags, uint64_t size, uint64_t align, uint64_t client_iova)
{
   if (flags & TU_SPARSE_VMA_MAP_ZERO)
      return vk_error(dev, VK_ERROR_FEATURE_NOT_PRESENT);
   const enum tu_bo_alloc_flags bo_flags =
      (flags & TU_SPARSE_VMA_REPLAYABLE) ? TU_BO_ALLOC_REPLAYABLE : TU_BO_ALLOC_NO_FLAGS;
   out_vma->flags = flags;
   out_vma->msm.size = size;
   out_vma->msm.backs_lazy_bo = false;
   unsigned retries = 0, ipc_waits = 0;
   VkResult result;
   do {
      result = darwin_allocate_iova(dev, size, client_iova, bo_flags, &out_vma->msm.iova);
      if (result != VK_ERROR_OUT_OF_DEVICE_MEMORY ||
          !darwin_capacity_retry_staged(dev, "sparse-iova", size, retries, &ipc_waits))
         break;
      ++retries;
   } while (true);
   darwin_capacity_done(dev, retries, result == VK_SUCCESS);
   if (result == VK_SUCCESS)
      *out_iova = out_vma->msm.iova;
   return tu_darwin_capacity_result(dev, result);
}

static void
darwin_sparse_vma_finish(struct tu_device *dev, struct tu_sparse_vma *vma)
{
   if (!vma->msm.backs_lazy_bo)
      darwin_free_iova(dev, vma->msm.iova, vma->msm.size);
}

static const struct tu_knl darwin_knl_funcs = {
   .name = "darwin",

   .device_init = darwin_device_init,
   .device_finish = darwin_device_finish,
   .device_get_gpu_timestamp = darwin_device_get_gpu_timestamp,
   .device_get_suspend_count = darwin_device_get_suspend_count,
   .device_check_status = darwin_device_check_status,
   .submitqueue_new = darwin_submitqueue_new,
   .submitqueue_close = darwin_submitqueue_close,
   .bo_init = darwin_bo_init,
   .bo_init_dmabuf = darwin_bo_init_dmabuf,
   .bo_init_host = darwin_bo_init_host,
   .bo_export_dmabuf = darwin_bo_export_dmabuf,
   .bo_map = darwin_bo_map,
   .bo_allow_dump = darwin_bo_allow_dump,
   .bo_finish = darwin_bo_finish,
   .bo_set_metadata = darwin_bo_set_metadata,
   .bo_get_metadata = darwin_bo_get_metadata,
   .submit_create = darwin_submit_create,
   .submit_finish = darwin_submit_finish,
   .submit_add_entries = darwin_submit_add_entries,
   .submit_add_bind = darwin_submit_add_bind,
   .queue_submit = darwin_queue_submit,
   .queue_wait_fence = darwin_queue_wait_fence,
   .sparse_vma_init = darwin_sparse_vma_init,
   .sparse_vma_finish = darwin_sparse_vma_finish,
};

VkResult
tu_knl_darwin_load(struct tu_instance *instance)
{
   if (instance->vk.enabled_extensions.KHR_display) {
      return vk_errorf(instance, VK_ERROR_INITIALIZATION_FAILED, "I can't KHR_display");
   }

   pthread_mutex_lock(&darwin_conn_lock);
   VkResult result = dw.open ? VK_SUCCESS : dw_open_connection(instance);
   pthread_mutex_unlock(&darwin_conn_lock);
   if (result != VK_SUCCESS) {
      if (result != VK_ERROR_INCOMPATIBLE_DRIVER)
         mesa_loge("NativeAdreno: could not open the kernel client (%d)", result);
      return result;
   }

   struct tu_physical_device *device = (struct tu_physical_device *)
      vk_zalloc(&instance->vk.alloc, sizeof(*device), 8, VK_SYSTEM_ALLOCATION_SCOPE_INSTANCE);
   if (!device) {
      dw_close_unused_connection();
      return vk_error(instance, VK_ERROR_OUT_OF_HOST_MEMORY);
   }

   const NativeAdrenoAbiDeviceInfo *info = &dw.info;

   device->instance = instance;
   device->local_fd = -1;
   device->master_fd = -1;
   device->kgsl_dma_fd = -1;
   snprintf(device->fd_path, sizeof(device->fd_path), "NativeAdrenoGpu");

   device->dev_id.chip_id = info->chip_id;
   device->dev_id.gpu_id = ((info->chip_id >> 24) & 0xff) * 100 +
                           ((info->chip_id >> 16) & 0xff) * 10 +
                           ((info->chip_id >> 8) & 0xff);
   /* The chip id decodes to the Adreno family only for kgsl-style ids; the freedreno device table matches this chip by
    * chip id (0x43050a01) alone. */
   if (info->chip_id == 0x43050a01)
      device->dev_id.gpu_id = 740;
   if (info->chip_id == 0x43051401)
      device->dev_id.gpu_id = 750;
   /* Gen8 ids do not decode either (0x44050001 would read as 6850): the A830 of SM8750, which Adreno830 reports. */
   if (info->chip_id == 0x44050001)
      device->dev_id.gpu_id = 830;
   device->gmem_size = debug_get_num_option("TU_GMEM", info->gmem_bytes);
   device->gmem_base = info->gmem_base;
   device->uche_trap_base = info->uche_trap_base;

   device->has_set_iova = !!(info->flags & NativeAdrenoDeviceClientIova);
   device->va_start = info->va_start;
   device->va_size = info->va_size;
   /* TU_DARWIN_LAZY_BOS=0: no lazily allocated memory type, as before (darwin_sparse_vma_init). */
   device->has_lazy_bos = device->has_set_iova && debug_get_bool_option("TU_DARWIN_LAZY_BOS", true);
   device->has_sparse = false;
   device->has_sparse_prr = false;
   device->has_raytracing = false;
   device->has_preemption = false;
   device->is_perf_cntr_selectable = false;
   device->has_cached_coherent_memory = /* Caihong's Query reports verified coherent owned allocations in bit 1. */
      !!(dw.params.flags & (1u << 1));
   device->has_host_import = !!(dw.params.flags & NativeAdrenoParamsHostImport);
   device->submitqueue_priority_count = 1;

   device->ubwc_config.highest_bank_bit = info->highest_bank_bit;
   device->ubwc_config.bank_swizzle_levels = info->ubwc_swizzle;
   device->ubwc_config.macrotile_mode =
      info->macrotile_mode ? FDL_MACROTILE_8_CHANNEL : FDL_MACROTILE_4_CHANNEL;

   device->timeline_type = vk_sync_timeline_get_type(&vk_darwin_sync_type);
   darwin_timeline_signal_orig = device->timeline_type.sync.signal;
   darwin_timeline_wait_orig = device->timeline_type.sync.wait;
   device->timeline_type.sync.signal = vk_darwin_timeline_signal;
   device->timeline_type.sync.wait_many = vk_darwin_timeline_wait_many;
   device->timeline_type.on_point_install = vk_darwin_timeline_notify;
   device->sync_types[0] = &vk_darwin_sync_type;
   device->sync_types[1] = &device->timeline_type.sync;
   device->sync_types[2] = NULL;

   device->heap.size = tu_get_system_heap_size(device);
   device->heap.flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
   /* The kernel's largest BO (Query's max_bo_bytes) within this connection's window (darwin_object_limit): maxMemoryAllocationSize,
    * maxBufferSize and the images' maxResourceSize. */
   device->max_bo_size = darwin_object_limit();

   instance->knl = &darwin_knl_funcs;

   result = tu_physical_device_init(device, instance);
   if (result == VK_SUCCESS) {
      /* The Darwin backend reads the resident GMU clock through ABI v2.
       * The generic chip table only describes persistence across Linux suspend. */
      NativeAdrenoAbiTimestamp first = {}, second = {};
      const kern_return_t first_status = dw_call(NativeAdrenoMethodGetTimestamp,
         NULL, 0, &first, sizeof(first));
      const kern_return_t second_status = dw_call(NativeAdrenoMethodGetTimestamp,
         NULL, 0, &second, sizeof(second));
      const bool available = first_status == KERN_SUCCESS && second_status == KERN_SUCCESS &&
         first.ticks != 0 && second.ticks >= first.ticks;
      device->has_gpu_timestamp = available;
      device->vk.supported_extensions.KHR_calibrated_timestamps = available;
      device->vk.supported_extensions.EXT_calibrated_timestamps = available;
   }
   /* The enumeration probe only needed the facts; the device takes the slot again in device_init. */
   dw_close_unused_connection();
   if (result != VK_SUCCESS) {
      mesa_loge("NativeAdreno: tu_physical_device_init failed (%d)", result);
      vk_free(&instance->vk.alloc, device);
      return result;
   }

   list_addtail(&device->vk.link, &instance->vk.physical_devices.list);
   darwin_limits_device = device;
   return VK_SUCCESS;
}
