/* Copyright © 2021 Igalia S.L.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */



#ifndef _TU_TRACEPOINTS_PERFETTO_H
#define _TU_TRACEPOINTS_PERFETTO_H

#include "util/perf/u_perfetto.h"
#ifdef ANDROID_LIBPERFETTO
#include <perfetto/trace/clock_snapshot.pbzero.h>
#include <perfetto/trace/gpu/gpu_render_stage_event.pbzero.h>
#include <perfetto/trace/gpu/vulkan_api_event.pbzero.h>
#endif

#include "tu_trace_bin_layout.h"
#include "vk_enum_to_str.h"
#include "vulkan/vulkan_core.h"

UNUSED static const char *tracepoint_names[] = {
   "start_cmd_buffer",
   "end_cmd_buffer",
   "start_secondary_cmd_buffer",
   "end_secondary_cmd_buffer",
   "start_render_pass",
   "end_render_pass",
   "start_draw",
   "end_draw",
   "start_binning_ib",
   "end_binning_ib",
   "start_concurrent_binning_ib",
   "end_concurrent_binning_ib",
   "start_draw_ib_sysmem",
   "end_draw_ib_sysmem",
   "start_draw_ib_gmem",
   "end_draw_ib_gmem",
   "start_concurrent_binning_barrier",
   "end_concurrent_binning_barrier",
   "start_generic_clear",
   "end_generic_clear",
   "start_gmem_clear",
   "end_gmem_clear",
   "start_sysmem_clear",
   "end_sysmem_clear",
   "start_sysmem_clear_all",
   "end_sysmem_clear_all",
   "start_gmem_load",
   "end_gmem_load",
   "start_gmem_store",
   "end_gmem_store",
   "start_sysmem_resolve",
   "end_sysmem_resolve",
   "start_custom_resolve",
   "end_custom_resolve",
   "start_blit_image",
   "end_blit_image",
   "start_clear_color_image",
   "end_clear_color_image",
   "start_clear_depth_stencil_image",
   "end_clear_depth_stencil_image",
   "start_copy_buffer_to_image",
   "end_copy_buffer_to_image",
   "start_copy_image_to_buffer",
   "end_copy_image_to_buffer",
   "start_copy_image",
   "end_copy_image",
   "start_resolve_image",
   "end_resolve_image",
   "start_fill_buffer",
   "end_fill_buffer",
   "start_copy_buffer",
   "end_copy_buffer",
   "start_update_buffer",
   "end_update_buffer",
   "start_slow_clear_lrz",
   "end_slow_clear_lrz",
   "start_disable_lrz",
   "end_disable_lrz",
   "start_compute",
   "end_compute",
   "start_compute_indirect",
   "end_compute_indirect",
   "warning_slow_clear_lrz",
   "warning_depth_image_no_lrz",
   "warning_lrz_disabled",
   "warning_lrz_write_disabled",
   "warning_fdm_force_disabled",
   "start_cmd_buffer_annotation",
   "end_cmd_buffer_annotation",
   "start_cmd_buffer_annotation_rp",
   "end_cmd_buffer_annotation_rp",
};

typedef void (*trace_payload_as_extra_func)(perfetto::protos::pbzero::GpuRenderStageEvent *, const void*, const void*);

static void UNUSED
trace_payload_as_extra_start_cmd_buffer(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_cmd_buffer *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("TUdebugFlags", 12);

      
      const char *str = payload->TUdebugFlags;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("IR3debugFlags", 13);

      
      const char *str = payload->IR3debugFlags;
      if (str != NULL)
          data->set_value(str);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);
   {
      auto data = event->add_extra_data();
      data->set_name("appName", 7);

      
      const char *str = payload->appName;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("engineName", 10);

      
      const char *str = payload->engineName;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("oneTimeSubmit", 13);

      
      const int slen = sprintf(buf, "%u", payload->oneTimeSubmit);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("simultaneousUse", 15);

      
      const int slen = sprintf(buf, "%u", payload->simultaneousUse);

      data->set_value(buf, slen);
   }

}
static void UNUSED
trace_payload_as_extra_end_cmd_buffer(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_cmd_buffer *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("preempt_latency", 15);

      const uint32_t* __preempt_latency = (const uint32_t*)((uint8_t *)indirect_data + 0);
      
      const int slen = sprintf(buf, "%u", *__preempt_latency);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("preempt_latency_rp_hash", 23);

      const uint64_t* __preempt_latency_rp_hash = (const uint64_t*)((uint8_t *)indirect_data + sizeof(uint32_t));
      
      const int slen = sprintf(buf, "0x%" PRIx64 "", (uint64_t)*__preempt_latency_rp_hash);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("renderpasses", 12);

      
      const int slen = sprintf(buf, "%u", payload->renderpasses);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("dispatches", 10);

      
      const int slen = sprintf(buf, "%u", payload->dispatches);

      data->set_value(buf, slen);
   }

}
static void UNUSED
trace_payload_as_extra_start_secondary_cmd_buffer(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_secondary_cmd_buffer *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);
   {
      auto data = event->add_extra_data();
      data->set_name("render_pass_continue", 20);

      
      const int slen = sprintf(buf, "%u", payload->render_pass_continue);

      data->set_value(buf, slen);
   }

}
static void UNUSED
trace_payload_as_extra_end_secondary_cmd_buffer(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_secondary_cmd_buffer *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_render_pass(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_render_pass *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("maxSamples", 10);

      
      const int slen = sprintf(buf, "%u", payload->maxSamples);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("clearCPP", 8);

      
      const int slen = sprintf(buf, "%u", payload->clearCPP);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("loadCPP", 7);

      
      const int slen = sprintf(buf, "%u", payload->loadCPP);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("storeCPP", 8);

      
      const int slen = sprintf(buf, "%u", payload->storeCPP);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("hasDepth", 8);

      
      const char *str = (payload->hasDepth ? "true" : "false");
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("ubwc", 4);

      
      const char *str = payload->ubwc;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("msrtss", 6);

      
      const char *str = (payload->msrtss ? "true" : "false");
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("cbDisableReason", 15);

      
      const char *str = payload->cbDisableReason;
      if (str != NULL)
          data->set_value(str);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);
   {
      auto data = event->add_extra_data();
      data->set_name("width", 5);

      
      const int slen = sprintf(buf, "%u", payload->width);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("height", 6);

      
      const int slen = sprintf(buf, "%u", payload->height);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("attachment_count", 16);

      
      const int slen = sprintf(buf, "%u", payload->attachment_count);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("numberOfBins", 12);

      
      const int slen = sprintf(buf, "%u", payload->numberOfBins);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("binWidth", 8);

      
      const int slen = sprintf(buf, "%u", payload->binWidth);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("binHeight", 9);

      
      const int slen = sprintf(buf, "%u", payload->binHeight);

      data->set_value(buf, slen);
   }

}
static void UNUSED
trace_payload_as_extra_end_render_pass(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_render_pass *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("tiledRender", 11);

      
      const char *str = (payload->tiledRender ? "true" : "false");
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("forceRenderModeReason", 21);

      
      const char *str = payload->forceRenderModeReason;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("drawCount", 9);

      
      const int slen = sprintf(buf, "%u", payload->drawCount);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("avgPerSampleBandwidth", 21);

      
      const int slen = sprintf(buf, "%u", payload->avgPerSampleBandwidth);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("lrz", 3);

      
      const char *str = (payload->lrz ? "true" : "false");
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("lrzDisableReason", 16);

      
      const char *str = payload->lrzDisableReason;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("lrzDisabledAtDraw", 17);

      
      const int slen = sprintf(buf, "%d", payload->lrzDisabledAtDraw);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("lrzWriteDisableReason", 21);

      
      const char *str = payload->lrzWriteDisableReason;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("lrzWriteDisabledAtDraw", 22);

      
      const int slen = sprintf(buf, "%d", payload->lrzWriteDisabledAtDraw);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("lrzStatus", 9);

      const uint32_t* __lrzStatus = (const uint32_t*)((uint8_t *)indirect_data + 0);
      
      const char *str = (fd_lrz_gpu_dir_to_str((enum fd_lrz_gpu_dir)(*__lrzStatus & 0xff)));
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("binInfo", 7);

      __typeof__(tu_bin_layout_data_json_serialize(U_TRACE_BACKEND_PERFETTO, (const struct tu_bin_layout_data *)payload->binInfo)) __free_binInfo =
        tu_bin_layout_data_json_serialize(U_TRACE_BACKEND_PERFETTO, (const struct tu_bin_layout_data *)payload->binInfo);
      
      const char *str = __free_binInfo;
      if (str != NULL)
          data->set_value(str);
      ralloc_free(__free_binInfo);
   }

}
static void UNUSED
trace_payload_as_extra_start_draw(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_draw *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("count", 5);

      
      const int slen = sprintf(buf, "%u", payload->count);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("vs_sha1", 7);

      
      const char *str = payload->vs_sha1;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("tcs_sha1", 8);

      
      const char *str = payload->tcs_sha1;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("tes_sha1", 8);

      
      const char *str = payload->tes_sha1;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("gs_sha1", 7);

      
      const char *str = payload->gs_sha1;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("fs_sha1", 7);

      
      const char *str = payload->fs_sha1;
      if (str != NULL)
          data->set_value(str);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_draw(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_draw *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_binning_ib(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_binning_ib *payload,
                                     const void *indirect_data)
{

   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_binning_ib(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_binning_ib *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_concurrent_binning_ib(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_concurrent_binning_ib *payload,
                                     const void *indirect_data)
{

   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_concurrent_binning_ib(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_concurrent_binning_ib *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_draw_ib_sysmem(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_draw_ib_sysmem *payload,
                                     const void *indirect_data)
{

   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_draw_ib_sysmem(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_draw_ib_sysmem *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_draw_ib_gmem(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_draw_ib_gmem *payload,
                                     const void *indirect_data)
{

   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_draw_ib_gmem(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_draw_ib_gmem *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_concurrent_binning_barrier(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_concurrent_binning_barrier *payload,
                                     const void *indirect_data)
{

   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_concurrent_binning_barrier(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_concurrent_binning_barrier *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_generic_clear(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_generic_clear *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("format", 6);

      
      const char *str = vk_format_description(payload->format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("ubwc", 4);

      
      const char *str = (payload->ubwc ? "true" : "false");
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("samples", 7);

      
      const int slen = sprintf(buf, "%u", payload->samples);

      data->set_value(buf, slen);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_generic_clear(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_generic_clear *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_gmem_clear(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_gmem_clear *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("format", 6);

      
      const char *str = vk_format_description(payload->format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("samples", 7);

      
      const int slen = sprintf(buf, "%u", payload->samples);

      data->set_value(buf, slen);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_gmem_clear(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_gmem_clear *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_sysmem_clear(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_sysmem_clear *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("format", 6);

      
      const char *str = vk_format_description(payload->format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("uses_3d_ops", 11);

      
      const int slen = sprintf(buf, "%u", payload->uses_3d_ops);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("samples", 7);

      
      const int slen = sprintf(buf, "%u", payload->samples);

      data->set_value(buf, slen);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_sysmem_clear(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_sysmem_clear *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_sysmem_clear_all(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_sysmem_clear_all *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("mrt_count", 9);

      
      const int slen = sprintf(buf, "%u", payload->mrt_count);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("rect_count", 10);

      
      const int slen = sprintf(buf, "%u", payload->rect_count);

      data->set_value(buf, slen);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_sysmem_clear_all(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_sysmem_clear_all *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_gmem_load(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_gmem_load *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("format", 6);

      
      const char *str = vk_format_description(payload->format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("force_load", 10);

      
      const int slen = sprintf(buf, "%u", payload->force_load);

      data->set_value(buf, slen);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_gmem_load(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_gmem_load *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_gmem_store(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_gmem_store *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("format", 6);

      
      const char *str = vk_format_description(payload->format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("fast_path", 9);

      
      const int slen = sprintf(buf, "%u", payload->fast_path);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("unaligned", 9);

      
      const int slen = sprintf(buf, "%u", payload->unaligned);

      data->set_value(buf, slen);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_gmem_store(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_gmem_store *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_sysmem_resolve(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_sysmem_resolve *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("format", 6);

      
      const char *str = vk_format_description(payload->format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_sysmem_resolve(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_sysmem_resolve *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_custom_resolve(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_custom_resolve *payload,
                                     const void *indirect_data)
{

   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_custom_resolve(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_custom_resolve *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_blit_image(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_blit_image *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("uses_3d_blit", 12);

      
      const int slen = sprintf(buf, "%u", payload->uses_3d_blit);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("src_format", 10);

      
      const char *str = vk_format_description(payload->src_format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("dst_format", 10);

      
      const char *str = vk_format_description(payload->dst_format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("layers", 6);

      
      const int slen = sprintf(buf, "%u", payload->layers);

      data->set_value(buf, slen);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_blit_image(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_blit_image *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_clear_color_image(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_clear_color_image *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("format", 6);

      
      const char *str = vk_format_description(payload->format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_clear_color_image(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_clear_color_image *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_clear_depth_stencil_image(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_clear_depth_stencil_image *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("format", 6);

      
      const char *str = vk_format_description(payload->format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_clear_depth_stencil_image(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_clear_depth_stencil_image *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_copy_buffer_to_image(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_copy_buffer_to_image *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("format", 6);

      
      const char *str = vk_format_description(payload->format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_copy_buffer_to_image(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_copy_buffer_to_image *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_copy_image_to_buffer(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_copy_image_to_buffer *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("format", 6);

      
      const char *str = vk_format_description(payload->format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_copy_image_to_buffer(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_copy_image_to_buffer *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_copy_image(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_copy_image *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("src_format", 10);

      
      const char *str = vk_format_description(payload->src_format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("dst_format", 10);

      
      const char *str = vk_format_description(payload->dst_format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_copy_image(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_copy_image *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_resolve_image(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_resolve_image *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("src_format", 10);

      
      const char *str = vk_format_description(payload->src_format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("dst_format", 10);

      
      const char *str = vk_format_description(payload->dst_format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_resolve_image(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_resolve_image *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_fill_buffer(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_fill_buffer *payload,
                                     const void *indirect_data)
{

   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_fill_buffer(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_fill_buffer *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("size", 4);

      
      const int slen = sprintf(buf, "%u", payload->size);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("unaligned", 9);

      
      const char *str = (payload->unaligned ? "true" : "false");
      if (str != NULL)
          data->set_value(str);
   }

}
static void UNUSED
trace_payload_as_extra_start_copy_buffer(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_copy_buffer *payload,
                                     const void *indirect_data)
{

   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_copy_buffer(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_copy_buffer *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("size", 4);

      
      const int slen = sprintf(buf, "%u", payload->size);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("unaligned", 9);

      
      const char *str = (payload->unaligned ? "true" : "false");
      if (str != NULL)
          data->set_value(str);
   }

}
static void UNUSED
trace_payload_as_extra_start_update_buffer(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_update_buffer *payload,
                                     const void *indirect_data)
{

   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_update_buffer(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_update_buffer *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("size", 4);

      
      const int slen = sprintf(buf, "%u", payload->size);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("unaligned", 9);

      
      const char *str = (payload->unaligned ? "true" : "false");
      if (str != NULL)
          data->set_value(str);
   }

}
static void UNUSED
trace_payload_as_extra_start_slow_clear_lrz(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_slow_clear_lrz *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("img_format", 10);

      
      const char *str = vk_format_description(payload->img_format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("img_width", 9);

      
      const int slen = sprintf(buf, "%u", payload->img_width);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("img_height", 10);

      
      const int slen = sprintf(buf, "%u", payload->img_height);

      data->set_value(buf, slen);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_slow_clear_lrz(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_slow_clear_lrz *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_disable_lrz(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_disable_lrz *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("img_format", 10);

      
      const char *str = vk_format_description(payload->img_format)->short_name;
      if (str != NULL)
          data->set_value(str);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("img_width", 9);

      
      const int slen = sprintf(buf, "%u", payload->img_width);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("img_height", 10);

      
      const int slen = sprintf(buf, "%u", payload->img_height);

      data->set_value(buf, slen);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_disable_lrz(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_disable_lrz *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_compute(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_compute *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("indirect", 8);

      
      const int slen = sprintf(buf, "%u", payload->indirect);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("unaligned", 9);

      
      const int slen = sprintf(buf, "%u", payload->unaligned);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("local_size_x", 12);

      
      const int slen = sprintf(buf, "%u", payload->local_size_x);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("local_size_y", 12);

      
      const int slen = sprintf(buf, "%u", payload->local_size_y);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("local_size_z", 12);

      
      const int slen = sprintf(buf, "%u", payload->local_size_z);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("num_groups_x", 12);

      
      const int slen = sprintf(buf, "%u", payload->num_groups_x);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("num_groups_y", 12);

      
      const int slen = sprintf(buf, "%u", payload->num_groups_y);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("num_groups_z", 12);

      
      const int slen = sprintf(buf, "%u", payload->num_groups_z);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("cs_sha1", 7);

      
      const char *str = payload->cs_sha1;
      if (str != NULL)
          data->set_value(str);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_compute(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_compute *payload,
                                     const void *indirect_data)
{
}
static void UNUSED
trace_payload_as_extra_start_compute_indirect(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_compute_indirect *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("unaligned", 9);

      
      const int slen = sprintf(buf, "%u", payload->unaligned);

      data->set_value(buf, slen);
   }
   {
      auto data = event->add_extra_data();
      data->set_name("cs_sha1", 7);

      
      const char *str = payload->cs_sha1;
      if (str != NULL)
          data->set_value(str);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_compute_indirect(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_compute_indirect *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("size", 4);

      const VkDispatchIndirectCommand* __size = (const VkDispatchIndirectCommand*)((uint8_t *)indirect_data + 0);
      
      const int slen = sprintf(buf, "%ux%ux%u", __size->x, __size->y, __size->z);

      data->set_value(buf, slen);
   }

}
static void UNUSED
trace_payload_as_extra_warning_slow_clear_lrz(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_warning_slow_clear_lrz *payload,
                                     const void *indirect_data)
{

   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_warning_depth_image_no_lrz(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_warning_depth_image_no_lrz *payload,
                                     const void *indirect_data)
{

   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_warning_lrz_disabled(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_warning_lrz_disabled *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("reason", 6);

      
      const char *str = payload->reason;
      if (str != NULL)
          data->set_value(str);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_warning_lrz_write_disabled(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_warning_lrz_write_disabled *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("reason", 6);

      
      const char *str = payload->reason;
      if (str != NULL)
          data->set_value(str);
   }
   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_warning_fdm_force_disabled(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_warning_fdm_force_disabled *payload,
                                     const void *indirect_data)
{

   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_start_cmd_buffer_annotation(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_cmd_buffer_annotation *payload,
                                     const void *indirect_data)
{

   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_cmd_buffer_annotation(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_cmd_buffer_annotation *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("str", 3);

      
      const char *str = payload->str;
      if (str != NULL)
          data->set_value(str);
   }

}
static void UNUSED
trace_payload_as_extra_start_cmd_buffer_annotation_rp(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_start_cmd_buffer_annotation_rp *payload,
                                     const void *indirect_data)
{

   event->set_command_buffer_handle((uint64_t)payload->command_buffer_handle);

}
static void UNUSED
trace_payload_as_extra_end_cmd_buffer_annotation_rp(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                                     const struct trace_end_cmd_buffer_annotation_rp *payload,
                                     const void *indirect_data)
{
   UNUSED char buf[128];

   {
      auto data = event->add_extra_data();
      data->set_name("str", 3);

      
      const char *str = payload->str;
      if (str != NULL)
          data->set_value(str);
   }

}

#endif /* _TU_TRACEPOINTS_PERFETTO_H */
