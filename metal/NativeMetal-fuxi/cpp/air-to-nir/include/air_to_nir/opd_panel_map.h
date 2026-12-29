// Common UBO layout for the Metal encoder and AIR lowering. Width is in
// texels, not the row pitch of either the FP16 or the BGRA attachment.
#pragma once
namespace nm::opd_panel {
constexpr unsigned logicalWidth = 2120;
constexpr unsigned logicalHeight = 3000;
constexpr unsigned textures = 128;
constexpr unsigned samplers = 232;
constexpr unsigned textureWords = textures / 32;
constexpr unsigned mapBytes = 4 * (textureWords + (samplers + 31) / 32);
constexpr unsigned vaOffset = 400;
constexpr unsigned vaBytes = vaOffset + mapBytes;
static_assert(mapBytes == 48 && vaBytes == 448);
#if OPD_RUNTIME_027
// The first spare bit after all 232 hardware sampler slots. Only the
// reflected CA backdrop at Metal texture index 3 can request a 3000-wide
// logical read. The bit is independent of the hardware sampler index.
constexpr unsigned backdropSlot = 3;
constexpr unsigned wideBit = samplers;
constexpr unsigned wideWord = textureWords + wideBit / 32;
constexpr unsigned wideWidth = logicalHeight;
static_assert(wideWord * 4 + 4 <= mapBytes);
#if OPD_RUNTIME_029
// The quarter-resolution CA framebuffer can have a non-GPU-aligned
// physical pitch. The shadow is a logical 750x530 image in this case.
constexpr unsigned quarterBit = wideBit + 1;
constexpr unsigned quarterWidth = logicalHeight / 4;
constexpr unsigned quarterHeight = logicalWidth / 4;
static_assert(quarterBit / 32 == wideBit / 32 && quarterBit < 256);
#endif
#endif
}
