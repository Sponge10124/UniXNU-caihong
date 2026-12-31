#include <metal_stdlib>
using namespace metal;

// v507/v515 32x32 tiled transpose shaders for portrait (2120x3000) -> landscape panel (3000x2120):
// 1. RGBA16Float (8 Bpp): src bpr=17024 (1064 uint4/row), dst bpr=24064 (1504 uint4/row)
// 2. BGRA8Unorm  (4 Bpp): src bpr=8512  (1064 uint2/row), dst bpr=12032 (1504 uint2/row)
// Threadgroup: 16x16 (256 threads), Grid: 67x94 (covers 2144x3008 pixels).
// Matches caiTurnRect(..., store=true, 0, 0, 2120, 3000, mounted) bit-for-bit.

kernel void cai_turn_mounted(
    device const uint4 *src [[buffer(0)]],
    device uint4 *dst [[buffer(1)]],
    uint2 gid [[threadgroup_position_in_grid]],
    uint2 lid [[thread_position_in_threadgroup]])
{
    threadgroup uint2 tile[32][33];

    const uint sx_pair = gid.x * 16u + lid.x; // 2*sx_pair < 2120 <=> sx_pair < 1060
    const uint sy0 = gid.y * 32u + lid.y;
    const uint sy1 = sy0 + 16u;
    if (sx_pair < 1060u) {
        if (sy0 < 3000u) {
            const uint4 v0 = src[sy0 * 1064u + sx_pair];
            tile[lid.y][2u * lid.x]      = v0.xy;
            tile[lid.y][2u * lid.x + 1u] = v0.zw;
        }
        if (sy1 < 3000u) {
            const uint4 v1 = src[sy1 * 1064u + sx_pair];
            tile[lid.y + 16u][2u * lid.x]      = v1.xy;
            tile[lid.y + 16u][2u * lid.x + 1u] = v1.zw;
        }
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);

    // Mounted: dst_px[sx * 3008 + (2999 - sy)] = src_px[sy * 2128 + sx].
    const uint ty_pair = 15u - lid.x;
    const uint sy_pair = gid.y * 16u + ty_pair;
    if (sy_pair < 1500u) {
        const uint dx_pair = 1499u - sy_pair;
        const uint r0 = gid.x * 32u + lid.y;
        const uint r1 = r0 + 16u;
        const uint t_hi = 2u * ty_pair + 1u;
        const uint t_lo = 2u * ty_pair;
        if (r0 < 2120u) {
            dst[r0 * 1504u + dx_pair] = uint4(tile[t_hi][lid.y], tile[t_lo][lid.y]);
        }
        if (r1 < 2120u) {
            dst[r1 * 1504u + dx_pair] = uint4(tile[t_hi][lid.y + 16u], tile[t_lo][lid.y + 16u]);
        }
    }
}

kernel void cai_turn_legacy(
    device const uint4 *src [[buffer(0)]],
    device uint4 *dst [[buffer(1)]],
    uint2 gid [[threadgroup_position_in_grid]],
    uint2 lid [[thread_position_in_threadgroup]])
{
    threadgroup uint2 tile[32][33];

    const uint sx_pair = gid.x * 16u + lid.x;
    const uint sy0 = gid.y * 32u + lid.y;
    const uint sy1 = sy0 + 16u;
    if (sx_pair < 1060u) {
        if (sy0 < 3000u) {
            const uint4 v0 = src[sy0 * 1064u + sx_pair];
            tile[lid.y][2u * lid.x]      = v0.xy;
            tile[lid.y][2u * lid.x + 1u] = v0.zw;
        }
        if (sy1 < 3000u) {
            const uint4 v1 = src[sy1 * 1064u + sx_pair];
            tile[lid.y + 16u][2u * lid.x]      = v1.xy;
            tile[lid.y + 16u][2u * lid.x + 1u] = v1.zw;
        }
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);

    // Legacy: dst_px[(2119 - sx) * 3008 + sy] = src_px[sy * 2128 + sx].
    const uint sy_pair = gid.y * 16u + lid.x;
    if (sy_pair < 1500u) {
        const uint sx0 = gid.x * 32u + lid.y;
        const uint sx1 = sx0 + 16u;
        const uint t_lo = 2u * lid.x;
        const uint t_hi = t_lo + 1u;
        if (sx0 < 2120u) {
            dst[(2119u - sx0) * 1504u + sy_pair] = uint4(tile[t_lo][lid.y], tile[t_hi][lid.y]);
        }
        if (sx1 < 2120u) {
            dst[(2119u - sx1) * 1504u + sy_pair] = uint4(tile[t_lo][lid.y + 16u], tile[t_hi][lid.y + 16u]);
        }
    }
}

kernel void cai_turn_mounted_bgra(
    device const uint2 *src [[buffer(0)]],
    device uint2 *dst [[buffer(1)]],
    uint2 gid [[threadgroup_position_in_grid]],
    uint2 lid [[thread_position_in_threadgroup]])
{
    threadgroup uint tile[32][33];

    const uint sx_pair = gid.x * 16u + lid.x; // 2*sx_pair < 2120 <=> sx_pair < 1060
    const uint sy0 = gid.y * 32u + lid.y;
    const uint sy1 = sy0 + 16u;
    if (sx_pair < 1060u) {
        if (sy0 < 3000u) {
            const uint2 v0 = src[sy0 * 1064u + sx_pair];
            tile[lid.y][2u * lid.x]      = v0.x;
            tile[lid.y][2u * lid.x + 1u] = v0.y;
        }
        if (sy1 < 3000u) {
            const uint2 v1 = src[sy1 * 1064u + sx_pair];
            tile[lid.y + 16u][2u * lid.x]      = v1.x;
            tile[lid.y + 16u][2u * lid.x + 1u] = v1.y;
        }
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);

    // Mounted BGRA: dst_px[sx * 3008 + (2999 - sy)] = src_px[sy * 2128 + sx].
    const uint ty_pair = 15u - lid.x;
    const uint sy_pair = gid.y * 16u + ty_pair;
    if (sy_pair < 1500u) {
        const uint dx_pair = 1499u - sy_pair;
        const uint r0 = gid.x * 32u + lid.y;
        const uint r1 = r0 + 16u;
        const uint t_hi = 2u * ty_pair + 1u;
        const uint t_lo = 2u * ty_pair;
        if (r0 < 2120u) {
            dst[r0 * 1504u + dx_pair] = uint2(tile[t_hi][lid.y], tile[t_lo][lid.y]);
        }
        if (r1 < 2120u) {
            dst[r1 * 1504u + dx_pair] = uint2(tile[t_hi][lid.y + 16u], tile[t_lo][lid.y + 16u]);
        }
    }
}

kernel void cai_turn_legacy_bgra(
    device const uint2 *src [[buffer(0)]],
    device uint2 *dst [[buffer(1)]],
    uint2 gid [[threadgroup_position_in_grid]],
    uint2 lid [[thread_position_in_threadgroup]])
{
    threadgroup uint tile[32][33];

    const uint sx_pair = gid.x * 16u + lid.x;
    const uint sy0 = gid.y * 32u + lid.y;
    const uint sy1 = sy0 + 16u;
    if (sx_pair < 1060u) {
        if (sy0 < 3000u) {
            const uint2 v0 = src[sy0 * 1064u + sx_pair];
            tile[lid.y][2u * lid.x]      = v0.x;
            tile[lid.y][2u * lid.x + 1u] = v0.y;
        }
        if (sy1 < 3000u) {
            const uint2 v1 = src[sy1 * 1064u + sx_pair];
            tile[lid.y + 16u][2u * lid.x]      = v1.x;
            tile[lid.y + 16u][2u * lid.x + 1u] = v1.y;
        }
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);

    // Legacy BGRA: dst_px[(2119 - sx) * 3008 + sy] = src_px[sy * 2128 + sx].
    const uint sy_pair = gid.y * 16u + lid.x;
    if (sy_pair < 1500u) {
        const uint sx0 = gid.x * 32u + lid.y;
        const uint sx1 = sx0 + 16u;
        const uint t_lo = 2u * lid.x;
        const uint t_hi = t_lo + 1u;
        if (sx0 < 2120u) {
            dst[(2119u - sx0) * 1504u + sy_pair] = uint2(tile[t_lo][lid.y], tile[t_hi][lid.y]);
        }
        if (sx1 < 2120u) {
            dst[(2119u - sx1) * 1504u + sy_pair] = uint2(tile[t_lo][lid.y + 16u], tile[t_hi][lid.y + 16u]);
        }
    }
}
