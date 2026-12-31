/* SPDX-License-Identifier: MIT */
/* Driver-owned, build-time embedded builtin variants. This is not a general
 * untrusted shader import API. Pack generation must use this exact compiler
 * source/profile and GPU, and the final driver must carry the normal owner
 * signature. No disk I/O, cache thread, fake completion or shader execution. */
#include "tu_builtin_cache.h"
#include "tu_device.h"
#include "tu_shader.h"
#include "tu_cs.h"
#include "ir3/ir3_compiler.h"
#include "ir3/ir3_shader.h"
#include "util/blob.h"
#include "util/mesa-blake3.h"

#ifdef TU_BUILTIN_PACK_HEADER
#include TU_BUILTIN_PACK_HEADER
#endif

static constexpr unsigned variant_count = GLOBAL_SH_COUNT + 2;
#ifdef TU_BUILTIN_PACK_HEADER
static_assert(variant_count == 23, "TUBUILT1 count must match the build-time pack validator");
#endif
static constexpr size_t max_pack_size = 4 * 1024 * 1024;
static constexpr size_t max_variant_size = 256 * 1024;

static void
identity(struct tu_device *dev, struct blob *out)
{
   blob_write_bytes(out, "TUBUILT1", 8);
   blob_write_uint32(out, 1);
   blob_write_uint32(out, variant_count);
   blob_write_bytes(out, TU_BUILTIN_SOURCE_ID, strlen(TU_BUILTIN_SOURCE_ID));
   blob_write_uint32(out, dev->physical_device->dev_id.gpu_id);
   blob_write_uint64(out, dev->physical_device->dev_id.chip_id);
   blob_write_uint64(out, ir3_shader_debug_hash_key());
   blob_write_uint32(out, sizeof(struct ir3_shader_variant));
   blob_write_uint32(out, VARIANT_CACHE_SIZE);
   blob_write_uint32(out, sizeof(struct ir3_const_state));
   blob_write_uint32(out, sizeof(struct ir3_shader_key));
   const struct ir3_compiler_options *o = &dev->compiler->options;
   uint32_t flags = o->push_ubo_with_preamble | (o->disable_cache << 1) |
      (o->storage_16bit << 2) | (o->storage_8bit << 3) |
      (o->lower_base_vertex << 4) | (o->shared_push_consts << 5) |
      (o->dual_color_blend_by_location << 6);
   blob_write_uint32(out, flags);
   blob_write_uint32(out, o->bindless_fb_read_descriptor);
   blob_write_uint32(out, o->bindless_fb_read_slot);
   blob_write_uint64(out, o->uche_trap_base);
}

static bool
available(const struct blob_reader *in, size_t bytes)
{
   return !in->overrun && bytes <= (size_t)(in->end - in->current);
}

/* Mesa blob uint32 fields align relative to the blob, including variant sub-blobs. */
static bool
read_uint32(struct blob_reader *in, uint32_t *value)
{
   const size_t offset = in->current - in->data;
   const size_t padding = align(offset, sizeof(*value)) - offset;
   if (!available(in, padding + sizeof(*value)))
      return false;
   for (size_t i = 0; i < padding; ++i) {
      if (in->current[i])
         return false;
   }
   *value = blob_read_uint32(in);
   return true;
}

static uint8_t
bool_byte(const bool *field)
{
   static_assert(sizeof(bool) == sizeof(uint8_t));
   uint8_t byte;
   memcpy(&byte, field, sizeof(byte));
   return byte;
}

static bool
valid_builtin_flags(const struct ir3_shader_variant *v)
{
   /* Global blits pass a zero tu_pvtmem_config and both noop FS variants
    * have no scratch. IR3 only selects per-wave layout for compute stages. */
   if (v->pvtmem_size || bool_byte(&v->pvtmem_per_wave) != 0)
      return false;

   /* IR3 copies the cache tail as bytes. Check standalone bools before any
    * typed read. VS/FS stage-specific flags and input flags are bitfields. */
   const bool *const flags[] = {
      &v->info.double_threadsize, &v->info.multi_dword_ldp_stp,
      &v->info.early_preamble, &v->info.uses_ray_intersection,
      &v->multi_pos_output, &v->dual_src_blend, &v->early_preamble,
      &v->frag_face, &v->color0_mrt, &v->writes_pos, &v->writes_smask,
      &v->writes_psize, &v->writes_viewport, &v->writes_stencilref,
      &v->writes_shading_rate, &v->reads_primid, &v->reads_shading_rate,
      &v->reads_smask, &v->fb_read, &v->has_ssbo, &v->bindless_tex,
      &v->bindless_samp, &v->bindless_ibo, &v->bindless_ubo, &v->need_pixlod,
      &v->need_full_quad, &v->need_driver_params, &v->no_earlyz, &v->has_kill,
      &v->sample_shading, &v->post_depth_coverage, &v->empty,
      &v->has_no_side_effects, &v->has_no_ds_effects, &v->prefetch_end_of_quad,
      &v->local_size_variable, &v->has_barrier,
   };
   for (const bool *flag : flags)
      if (bool_byte(flag) > 1)
         return false;
   for (const auto &output : v->outputs)
      if (bool_byte(&output.half) > 1)
         return false;
   for (const auto &prefetch : v->sampler_prefetch)
      if (bool_byte(&prefetch.bindless) > 1)
         return false;
   for (const auto &range : v->const_state->ubo_state.range)
      if (bool_byte(&range.ubo.bindless) > 1 || bool_byte(&range.ubo.global) > 1 ||
          bool_byte(&range.can_speculate) > 1)
         return false;
   return true;
}

static bool
valid_metadata(const struct ir3_shader_variant *v)
{
   if (v->outputs_count > ARRAY_SIZE(v->outputs) ||
       v->inputs_count > ARRAY_SIZE(v->inputs) ||
       v->num_sampler_prefetch > ARRAY_SIZE(v->sampler_prefetch) ||
       v->astc_srgb.count > ARRAY_SIZE(v->astc_srgb.orig_idx) ||
       v->tg4.count > ARRAY_SIZE(v->tg4.orig_idx) ||
       v->stream_output.num_outputs || v->input_size)
      return false;

   const auto *cs = v->const_state;
   const unsigned max_const = v->type == MESA_SHADER_VERTEX ?
      v->compiler->max_const_geom : v->compiler->max_const_frag;
   /* Fixed blit and empty shaders use no push constants. Inspect the bytes
    * before tu_pipeline reads this serialized enum as a typed value. */
   const auto none = IR3_PUSH_CONSTS_NONE;
   if (memcmp(&cs->push_consts_type, &none, sizeof(none)) ||
       cs->ubo_state.num_enabled > ARRAY_SIZE(cs->ubo_state.range) ||
       cs->allocs.max_const_offset_vec4 > max_const || v->constlen > max_const ||
       cs->allocs.consts[IR3_CONST_ALLOC_DRIVER_PARAMS].offset_vec4 > max_const ||
       cs->num_driver_params > max_const * 4)
      return false;

   /* tu_clear_blit builds vertex-ID-only VS with position and one other
    * output, and FS with at most one vec4 varying. This bounds VPC linkage
    * (including the appended position and layer) and the interpolation arrays. */
   if (v->type == MESA_SHADER_VERTEX) {
      if (v->attr_in || v->outputs_count > 2)
         return false;
      for (unsigned i = 0; i < v->outputs_count; ++i)
         if (v->outputs[i].view)
            return false;
      for (unsigned i = 0; i < v->inputs_count; ++i) {
         const auto &input = v->inputs[i];
         if (!input.sysval && input.regid != regid(63, 0))
            return false;
      }
   } else {
      unsigned varyings = 0;
      if (v->total_in > 4)
         return false;
      for (unsigned i = 0; i < v->inputs_count; ++i) {
         const auto &input = v->inputs[i];
         if (input.bary && input.compmask &&
             (++varyings > 1 || input.inloc + util_last_bit(input.compmask) > 4))
            return false;
      }
      if (v->num_sampler_prefetch) {
         uint32_t bary;
         static_assert(sizeof(bary) == sizeof(v->prefetch_bary_type));
         memcpy(&bary, &v->prefetch_bary_type, sizeof(bary));
         if (bary >= IJ_COUNT)
            return false;
         const opc_t sam = OPC_SAM;
         for (unsigned i = 0; i < v->num_sampler_prefetch; ++i)
            if (memcmp(&v->sampler_prefetch[i].tex_opc, &sam, sizeof(sam)))
               return false;
      }
   }
   return true;
}

static VkResult
read_variant(struct blob_reader *in, struct ir3_compiler *compiler, void *owner,
             mesa_shader_stage stage, struct ir3_shader_variant **variant)
{
   /* Match ir3_shader_assemble and ir3_nir_lower_load_constant in bytes. */
   const uint64_t instr_align = uint64_t(compiler->instr_align) * sizeof(uint64_t);
   const uint64_t const_align = uint64_t(compiler->const_upload_unit) * 4 * sizeof(uint32_t);
   if (!instr_align || !const_align)
      return VK_ERROR_INITIALIZATION_FAILED;
   const struct ir3_shader_key key = {};
   const void *serialized_key = blob_read_bytes(in, sizeof(key));
   uint32_t serialized_stage;
   if (!serialized_key || memcmp(serialized_key, &key, sizeof(key)) ||
       !read_uint32(in, &serialized_stage) || serialized_stage != (uint32_t)stage ||
       !available(in, 1))
      return VK_ERROR_INITIALIZATION_FAILED;
   const uint8_t mergedregs = blob_read_uint8(in);
   if (mergedregs > 1)
      return VK_ERROR_INITIALIZATION_FAILED;
   const bool merged = mergedregs;

   struct ir3_shader_variant *v = rzalloc(owner, struct ir3_shader_variant);
   if (!v)
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   v->const_state = rzalloc(v, struct ir3_const_state);
   if (!v->const_state)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   const bool has_binning = stage == MESA_SHADER_VERTEX && ir3_has_binning_vs(&key);
   for (unsigned i = 0; i <= has_binning; ++i) {
      struct ir3_shader_variant *part = v;
      if (i) {
         part = rzalloc(v, struct ir3_shader_variant);
         if (!part)
            return VK_ERROR_OUT_OF_HOST_MEMORY;
         v->binning = part;
         part->binning_pass = true;
         part->nonbinning = v;
         part->const_state = v->const_state;
      }
      part->compiler = compiler;
      part->key = key;
      part->type = stage;
      if (!available(in, VARIANT_CACHE_SIZE))
         return VK_ERROR_INITIALIZATION_FAILED;
      blob_copy_bytes(in, VARIANT_CACHE_PTR(part), VARIANT_CACHE_SIZE);
      const size_t size = part->info.size;
      const size_t words = part->info.sizedwords;
      const size_t offset = part->info.constant_data_offset;
      /* ir3_collect_info pads to the group boundary or to the last
       * instruction plus four NOPs, whichever is larger. */
      const uint64_t group_slots = uint64_t(part->instrlen) * compiler->instr_align;
      if (!words || words % 2 || size % instr_align || words > size / sizeof(uint32_t) ||
          !part->instrlen || words / 2 < group_slots || words / 2 > group_slots + 4 ||
          offset > size || offset % const_align ||
          part->constant_data_size > size - offset || part->constant_data_size % const_align ||
          (part->constant_data_size && offset < words * sizeof(uint32_t)) ||
          memcmp(&part->mergedregs, &merged, sizeof(merged)) || !available(in, size))
         return VK_ERROR_INITIALIZATION_FAILED;
      const void *bin = blob_read_bytes(in, size);
      if (!i) {
         if (!available(in, sizeof(*part->const_state)))
            return VK_ERROR_INITIALIZATION_FAILED;
         blob_copy_bytes(in, part->const_state, sizeof(*part->const_state));
      }
      if (!valid_builtin_flags(part) || !valid_metadata(part))
         return VK_ERROR_INITIALIZATION_FAILED;
      part->bin = (uint32_t *)ralloc_memdup(part, bin, size);
      if (!part->bin)
         return VK_ERROR_OUT_OF_HOST_MEMORY;
      if (!compiler->info->props.load_shader_consts_via_preamble) {
         uint32_t n;
         if (!read_uint32(in, &n) || n % 4 || n > max_variant_size / sizeof(uint32_t) ||
             (i && n != v->imm_state.size) || !available(in, n * sizeof(uint32_t)))
            return VK_ERROR_INITIALIZATION_FAILED;
         if (n) {
            const size_t bytes = n * sizeof(uint32_t);
            part->imm_state.values = (uint32_t *)ralloc_memdup(part, blob_read_bytes(in, bytes), bytes);
            if (!part->imm_state.values)
               return VK_ERROR_OUT_OF_HOST_MEMORY;
         }
         part->imm_state.size = part->imm_state.count = n;
      }
   }
   if (in->current != in->end)
      return VK_ERROR_INITIALIZATION_FAILED;
   *variant = v;
   return VK_SUCCESS;
}

static VkResult
decode(struct tu_device *dev, const void *data, size_t size, void *owner,
       struct ir3_shader_variant **variants)
{
   uint8_t digest[BLAKE3_OUT_LEN];
   if (strlen(TU_BUILTIN_SOURCE_ID) != 64 || !data || size > max_pack_size || size < sizeof(digest))
      return VK_ERROR_INITIALIZATION_FAILED;
   size -= sizeof(digest);
   _mesa_blake3_compute(data, size, digest);
   if (memcmp(digest, (const uint8_t *)data + size, sizeof(digest)))
      return VK_ERROR_INITIALIZATION_FAILED;

   struct blob header;
   blob_init(&header);
   identity(dev, &header);
   const size_t prefix = header.size;
   VkResult result = header.out_of_memory ? VK_ERROR_OUT_OF_HOST_MEMORY :
      prefix > size || memcmp(header.data, data, prefix) ? VK_ERROR_INITIALIZATION_FAILED : VK_SUCCESS;
   blob_finish(&header);
   if (result != VK_SUCCESS)
      return result;

   struct blob_reader in;
   blob_reader_init(&in, (const uint8_t *)data + prefix, size - prefix);
   size_t words = 0;
   for (unsigned i = 0; i < variant_count; ++i) {
      uint32_t index, length;
      if (!read_uint32(&in, &index) || index != i || !read_uint32(&in, &length) ||
          !length || length > max_variant_size || !available(&in, length))
         return VK_ERROR_INITIALIZATION_FAILED;
      struct blob_reader entry;
      blob_reader_init(&entry, blob_read_bytes(&in, length), length);
      const auto stage = i <= GLOBAL_SH_VS_CLEAR ? MESA_SHADER_VERTEX : MESA_SHADER_FRAGMENT;
      result = read_variant(&entry, dev->compiler, owner, stage, &variants[i]);
      if (result != VK_SUCCESS)
         return result;
      if (i < GLOBAL_SH_COUNT) {
         /* The global BO upload in compile_shader copies only instructions. */
         if (variants[i]->constant_data_size)
            return VK_ERROR_INITIALIZATION_FAILED;
         words += align(variants[i]->info.sizedwords, 32);
      }
   }
   return words <= ARRAY_SIZE(((struct tu6_global *)0)->shaders) && in.current == in.end ?
      VK_SUCCESS : VK_ERROR_INITIALIZATION_FAILED;
}

static bool
builtin_pack_eligible(const struct tu_device *dev)
{
   /* Custom hardware features and IR3 debugging must take the compiler path. */
   return !dev->compiler->info->has_feature_overrides && !ir3_shader_debug &&
          !ir3_shader_override_path && !ir3_shader_bisect_need_shader_key() &&
          ir3_shader_gcm != 1 && ir3_shader_gcm != 2;
}

#ifdef TU_BUILTIN_PACK_HEADER
static VkResult
load_pack(struct tu_device *dev, const void *data, size_t size)
{
   if (!builtin_pack_eligible(dev))
      return VK_SUCCESS;
   void *owner = ralloc_context(NULL);
   if (!owner)
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   struct ir3_shader_variant *variants[variant_count] = {};
   VkResult result = decode(dev, data, size, owner, variants);
   if (result != VK_SUCCESS) {
      ralloc_free(owner);
      /* Incompatible packs leave every builtin on the normal compiler path. */
      return result == VK_ERROR_INITIALIZATION_FAILED ? VK_SUCCESS : result;
   }
   memcpy(dev->builtin_variants, variants, sizeof(variants));
   dev->builtin_cache_owner = owner;
   return VK_SUCCESS;
}
#endif

VkResult
tu_builtin_pack_load(struct tu_device *dev)
{
#ifdef TU_BUILTIN_PACK_HEADER
   return load_pack(dev, tu_builtin_pack_bytes, sizeof(tu_builtin_pack_bytes));
#else
   return VK_SUCCESS;
#endif
}

/* Explicit offline tool interfaces. They never load a pack into a running
 * device, replace a shader, submit commands, or change Vulkan feature reports. */
extern "C" __attribute__((visibility("default"))) VkResult
tu_export_builtin_shader_pack(VkDevice handle, size_t *size, void *data)
{
   VK_FROM_HANDLE(tu_device, dev, handle);
   if (!dev || !size || strlen(TU_BUILTIN_SOURCE_ID) != 64 || !builtin_pack_eligible(dev))
      return VK_ERROR_INITIALIZATION_FAILED;
   struct blob out;
   blob_init(&out);
   identity(dev, &out);
   VkResult result = VK_SUCCESS;
   for (unsigned i = 0; i < variant_count && !out.out_of_memory; ++i) {
      const struct ir3_shader_variant *v = i < GLOBAL_SH_COUNT ? dev->global_shader_variants[i] :
         (i == GLOBAL_SH_COUNT ? dev->empty_fs->variant : dev->empty_fs_fdm->variant);
      if (!v) {
         result = VK_ERROR_INITIALIZATION_FAILED;
         break;
      }
      struct blob entry;
      blob_init(&entry);
      ir3_blob_write{&entry}.variant(v);
      if (entry.out_of_memory) {
         result = VK_ERROR_OUT_OF_HOST_MEMORY;
      } else if (entry.size > max_variant_size ||
                 align(out.size, 4) + 8 + entry.size > max_pack_size - BLAKE3_OUT_LEN) {
         result = VK_ERROR_INITIALIZATION_FAILED;
      } else {
         blob_write_uint32(&out, i);
         blob_write_uint32(&out, entry.size);
         blob_write_bytes(&out, entry.data, entry.size);
      }
      blob_finish(&entry);
      if (result != VK_SUCCESS)
         break;
   }
   if (result == VK_SUCCESS && !out.out_of_memory) {
      uint8_t digest[BLAKE3_OUT_LEN];
      _mesa_blake3_compute(out.data, out.size, digest);
      if (blob_write_bytes(&out, digest, sizeof(digest))) {
         if (data && *size < out.size)
            result = VK_INCOMPLETE;
         else if (data)
            memcpy(data, out.data, out.size);
         *size = out.size;
      }
   }
   if (out.out_of_memory)
      result = VK_ERROR_OUT_OF_HOST_MEMORY;
   blob_finish(&out);
   return result;
}

extern "C" __attribute__((visibility("default"))) VkResult
tu_validate_builtin_shader_pack(VkDevice handle, size_t size, const void *data)
{
   VK_FROM_HANDLE(tu_device, dev, handle);
   if (!dev || !builtin_pack_eligible(dev))
      return VK_ERROR_INITIALIZATION_FAILED;
   void *owner = ralloc_context(NULL);
   if (!owner)
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   struct ir3_shader_variant *variants[variant_count] = {};
   VkResult result = decode(dev, data, size, owner, variants);
   ralloc_free(owner);
   return result;
}
