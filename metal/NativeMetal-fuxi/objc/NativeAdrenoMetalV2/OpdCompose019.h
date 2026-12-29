// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <cstdint>
#include <cstring>

// Preserve exactly the union of the encoder's 64x32 cache-line-aligned
// scissors when the 16-entry fast list fills. Storage lives in a per-CB
// slot table. No per-pass allocation or zeroing until the first overflow.
struct OpdFbCoverage019 {
    uint64_t rows[96];

    static bool valid(uint32_t x, uint32_t y, uint32_t r, uint32_t b) {
        return x < r && y < b && r <= 4096 && b <= 3072 &&
               !((x | r) & 63u) && !((y | b) & 31u);
    }
    static uint64_t bits(uint32_t x, uint32_t r) {
        // valid guarantees 0 <= x/64 <= 63 and 1 <= r/64 <= 64.
        return (UINT64_MAX << (x >> 6)) & (UINT64_MAX >> (64u - (r >> 6)));
    }
    bool write(uint32_t x, uint32_t y, uint32_t r, uint32_t b) {
        if (!valid(x,y,r,b)) return false;
        uint64_t mask = bits(x,r);
        for (uint32_t i=y>>5; i<(b>>5); ++i) rows[i] |= mask;
        return true;
    }
    template<typename Rect, size_t N> bool start(const Rect (&rects)[N]) {
        std::memset(rows, 0, sizeof(rows));
        for (const auto &a : rects)
            if (!write(a.x0,a.y0,a.x1,a.y1)) return false;
        return true;
    }
    bool overlaps(uint32_t x, uint32_t y, uint32_t r, uint32_t b) const {
        if (!valid(x,y,r,b)) return true;
        uint64_t mask = bits(x,r);
        for (uint32_t i=y>>5; i<(b>>5); ++i)
            if (rows[i] & mask) return true;
        return false;
    }
};

// Exact, reduced panel aspect only. No full-screen, icon, arbitrary crop,
// non-2D texture or unrelated backdrop sizes in this path.
static inline bool opdPreview019(uint64_t w, uint64_t h) {
    const auto a = w < h ? w : h, b = w < h ? h : w;
    return a >= 265 && a <= 1060 && b <= 1500 && a * 75 == b * 53;
}
