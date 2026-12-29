#pragma once
#include <algorithm>
#include <cstdint>

// Only for linear A750 compositor passes which load and store the same
// attachment. The global union remains the conservative budget for PM4,
// binning and IB2. Narrow just the per-tile blit rects. No viewport,
// rasterizer scissor, resolve orientation, or surface offsets change.
namespace nm::pm4 {
struct OpdTileClip {
    static constexpr uint32_t capacity = 32;
    using Rect = NmA740GmemClipRect;
    Rect rects[capacity];
    uint32_t mask = 0;
    bool enabled = false;

    void begin(const NmA740GmemTilePlan &p, uint32_t width, uint32_t height) {
        enabled = p.bin_w && p.bin_h && !(p.bin_w % NM_A740_GMEM_ALIGN_W)
            && !(p.bin_h % NM_A740_GMEM_ALIGN_H) && p.total_tiles > 1 && p.total_tiles <= capacity
            && uint64_t(p.tile_count_x) * p.tile_count_y == p.total_tiles
            && (width == 2120 ? height == 3000 : width == 3000 && height == 2120)
            && p.tile_count_x == (width - 1) / p.bin_w + 1
            && p.tile_count_y == (height - 1) / p.bin_h + 1
            && p.resolve_w_aligned == ((width + 15u) & ~15u)
            && p.resolve_h_aligned == ((height + 3u) & ~3u);
        mask = 0;
    }

    void add(const NmA740GmemTilePlan &p, uint32_t x, uint32_t y, uint32_t r, uint32_t b) {
        if (!enabled || x >= r || y >= b) return;
        if (r > p.resolve_w_aligned || b > p.resolve_h_aligned ||
            (!x && !y && r + 15 >= p.resolve_w_aligned && b + 3 >= p.resolve_h_aligned)) {
            enabled = false;
            return;
        }
        const uint32_t firstX = x / p.bin_w, lastX = (r - 1u) / p.bin_w;
        const uint32_t firstY = y / p.bin_h, lastY = (b - 1u) / p.bin_h;
        x &= ~15u;
        y &= ~3u;
        r = (r + 15u) & ~15u;
        b = (b + 3u) & ~3u;
        for (uint32_t ty = firstY; ty <= lastY; ++ty) {
            for (uint32_t tx = firstX; tx <= lastX; ++tx) {
                const uint32_t i = ty * p.tile_count_x + tx;
                const uint32_t bit = 1u << i;
                const uint32_t left = tx * p.bin_w, top = ty * p.bin_h;
                const Rect a{std::max(left, x), std::max(top, y),
                             std::min(left + p.bin_w, r), std::min(top + p.bin_h, b)};
                auto &o = rects[i];
                if (!(mask & bit)) {
                    o = a;
                    mask |= bit;
                } else {
                    o.x0 = std::min(o.x0, a.x0);
                    o.y0 = std::min(o.y0, a.y0);
                    o.x1 = std::max(o.x1, a.x1);
                    o.y1 = std::max(o.y1, a.y1);
                }
            }
        }
    }
    const Rect *at(const NmA740GmemTilePlan &p, uint32_t tx, uint32_t ty) const {
        const uint32_t i = ty * p.tile_count_x + tx;
        return enabled && i < capacity && (mask & (1u << i)) ? rects + i : nullptr;
    }
};
}
