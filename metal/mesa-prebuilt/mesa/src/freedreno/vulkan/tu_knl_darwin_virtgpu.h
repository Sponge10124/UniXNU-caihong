/*
 * Turnip's Darwin backend over the guest's virtio GPU (tu_knl_darwin_virtgpu.cc): the NativeAdreno ABI methods tu_knl_darwin.cc
 * calls, served by a DRM native context (NativeAdreno's virtgpu methods) in the msm protocol of the host's drm2kgsl.
 * SPDX-License-Identifier: MIT
 */
#ifndef TU_KNL_DARWIN_VIRTGPU_H
#define TU_KNL_DARWIN_VIRTGPU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <mach/mach.h>

/* TU_DARWIN_VIRTGPU=1 */
bool dwv_enabled(void);
/* The DRM context, its msm shmem and its submit queue; closing the connection ends them all. */
kern_return_t dwv_open(void);
uint32_t dwv_priorities(void);
kern_return_t dwv_set_priority(uint32_t priority);
kern_return_t dwv_set_deadline(void);
void dwv_close(void);
/* One NativeAdreno ABI method, as dw_call would make it. */
kern_return_t dwv_call(uint32_t method, const void *in, size_t in_size, void *out, size_t out_size);
/* A BO's CPU view: its guest pages mapped into this task (it lasts until BoFree). */
kern_return_t dwv_map(uint64_t handle, void **address, uint64_t *bytes);

#endif
