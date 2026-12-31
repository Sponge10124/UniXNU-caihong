#pragma once
#include <stdint.h>

// Caller holds the IOSurface root's cache lock. In-flight or failed writes
// may never satisfy a later wrapper's load. A newer writer owns publication.
struct OpdRotationState {
    uint64_t epoch = 0;
    uint32_t seed = 0;
    bool valid = false;

    uint64_t begin() { valid = false; return ++epoch; }
    bool canReuse(uint32_t currentSeed) const { return valid && seed == currentSeed; }
    bool canLoad(uint64_t ownWrite, uint32_t currentSeed) const {
        return (ownWrite && ownWrite == epoch) || canReuse(currentSeed);
    }
    // A second wrapper can predate the first draw. Its local initialized
    // flag is only a snapshot. Use the owning cache's current write ticket
    // and the IOSurface seed, including for two wrappers in one buffer.
    bool loadCached(uint64_t ownWrite, uint32_t ownSeed, uint32_t currentSeed) const {
        return ownWrite == epoch && ownWrite ? ownSeed == currentSeed : canReuse(currentSeed);
    }
    bool finish(uint64_t ticket, uint32_t initialSeed, uint32_t currentSeed, bool storedAndRetired) {
        if (ticket != epoch) return false;
        valid = storedAndRetired && initialSeed == currentSeed;
        seed = currentSeed;
        return true;
    }
};

// The existing tiled transpose reads 1064 pairs per row. Rounding only the
// byte pitch to 64 gave 16960 instead of 17024 for an FP16 logical panel.
static inline uint64_t opdLogicalPitch(uint64_t width, uint64_t height, unsigned bytes,
                                       uint64_t physicalPitch, bool fp16) {
    if (width == 2120 && height == 3000 && bytes == 8 && physicalPitch == 24064 && fp16)
        return 17024;
    return (width * bytes + 63u) & ~uint64_t(63);
}

struct OpdTurnGrid {
    uint32_t x = 67, y = 94, row = 0;
};

// 16 x 16 threads transpose a 32 x 32 tile. For mode 3, the destination
// column is the source row. Advance both row origins by the same amount.
// The last tile is only 24 rows high and relies on the original shader's
// absolute boundary check. Never rebase a launch reaching that tile.
static inline OpdTurnGrid opdTurnGrid(uint32_t mode, uint32_t x0, uint32_t y0,
                                      uint32_t x1, uint32_t y1) {
    if (mode != 3 || x0 >= x1 || y0 >= y1 || x1 > 2120 || y1 > 3000) return {};
    const uint32_t row = y1 <= 2976 ? y0 & ~63u : 0u;
    return {(x1 + 31u) / 32u, (y1 - row + 31u) / 32u, row};
}

// Legacy mode 3 transposes each 32x32 block. The shader clamps against
// 3000 relative to the buffer binding. For a nonzero origin no lane may
// rely on that clamp. Align bottom regions backwards from row 3000, so
// their last lane ends exactly at the allocation boundary. Origins are
// multiples of eight pixels, satisfying both uint2 and uint4 alignment.
static inline OpdTurnGrid opdRegionGrid(uint32_t mode, uint32_t x0, uint32_t y0,
                                        uint32_t x1, uint32_t y1) {
    if (mode != 3 || x0 >= x1 || y0 >= y1 || x1 > 2120 || y1 > 3000) return {};
    const uint32_t tail = 3000u % 32u;
    uint32_t row = y0 & ~31u;
    if (y1 > 3000u - tail)
        row = y0 < tail ? 0u : tail + ((y0 - tail) & ~31u);
    return {(x1 + 31u) / 32u, (y1 - row + 31u) / 32u, row};
}

// Aliased color heap allocations cannot inherit compression metadata from
// the preceding texture. The sizing and creation paths use the same policy.
static inline bool opdHeapColorCompression(const char *allow, const char *disableHeap,
                                           const char *disableAll) {
    return allow && allow[0] == '1' &&
           !(disableHeap && disableHeap[0] && disableHeap[0] != '0') &&
           !(disableAll && disableAll[0] && disableAll[0] != '0');
}

// Only eligible Mercury MRT buffers use this pool. Keep the original
// finite timeout so progress never requires the next buffer to retire.
#if OPD_RUNTIME_016
static constexpr int opdPosterInFlight = 1;
#else
static constexpr int opdPosterInFlight = 2;
#endif
static constexpr int64_t opdPosterTimeoutNs = 16000000;

static inline bool opdPosterPass(uint32_t w, uint32_t h, uint32_t count) {
    return count == 2 && ((w == 2120 && h == 3000) || (w == 3000 && h == 2120));
}

// Producer pacing is independent of whether the attachments can be stored
// to system memory. Both the short and transition passes use memoryless MRTs.
static inline bool opdPosterThrottle(uint32_t w, uint32_t h, uint32_t mrt,
                                     uint32_t draws, uint32_t dispatches,
                                     bool waits, bool signals, bool segmented) {
    return opdPosterPass(w, h, mrt) && draws > 0 && draws <= 16 && !dispatches &&
           !waits && !signals && !segmented;
}

// A zero renderTargetArrayLength represents the default single slice.
static inline unsigned opdPosterReject(uint32_t layers, uint32_t samples, bool resolve,
                                       bool depth, bool queries, bool both, bool stored, bool backed) {
    return (layers > 1 ? 1u : 0u) | (samples > 1 ? 2u : 0u) |
           (resolve ? 4u : 0u) | (depth ? 8u : 0u) | (queries ? 16u : 0u) |
           (!both ? 32u : 0u) | (!stored ? 64u : 0u) | (!backed ? 128u : 0u);
}

// A framebuffer fetch in *panel* coordinates may use the stored logical
// image plus the 270-degree sample map. A logical view must not turn twice.
static inline bool opdLinearPanel(bool backboard, uint32_t fourcc, uint64_t w,
                                  uint64_t h, uint64_t pitch) {
    return backboard && fourcc == 0x42475241u && w == 3000 && h == 2120 && pitch == 12032;
}

static inline bool opdPanelAlias(uint64_t w, uint64_t h, uint64_t logicalW,
                                 uint64_t logicalH, unsigned mode, unsigned bpp,
                                 uint64_t pitch, uint64_t physicalPitch,
                                 uint64_t offset, uint64_t bytes) {
    if (mode != 3 || w != 3000 || h != 2120 || logicalW != h || logicalH != w ||
        offset || pitch != physicalPitch) return false;
    if (!((bpp == 4 && pitch == 12032) || (bpp == 8 && pitch == 24064))) return false;
    return bytes >= (h - 1) * pitch + w * bpp && bytes <= h * pitch;
}

// Never guess for a box that also fits the physical view unless the
// destination is itself a full portrait image. Avoid overflowing x+w/y+h.
static inline bool opdPortraitCrop(uint64_t x, uint64_t y, uint64_t w, uint64_t h,
                                   uint64_t dx, uint64_t dy, uint64_t dw, uint64_t dh) {
    return w && h && x < 2120 && y < 3000 && w <= 2120-x && h <= 3000-y &&
           dx < dw && dy < dh && w <= dw-dx && h <= dh-dy &&
           (y+h > 2120 || (dw == 2120 && dh == 3000));
}

#if OPD_RUNTIME_017
// Each bit represents 64 consecutive source rows. A non-render write,
// an unavailable scissor or a clear taints the whole mask. The legacy
// transpose reads 32 rows at a time, with a special partial tile at 3000.
static inline uint64_t opdRows017(uint32_t y0, uint32_t y1) {
    if (y0 >= y1 || y1 > 3000u) return UINT64_MAX;
    return (UINT64_MAX << (y0 / 64u)) & ((uint64_t(1) << ((y1 + 63u) / 64u)) - 1u);
}

struct OpdTurnSplit017 {
    OpdTurnGrid first, last;
    uint32_t saved;
};

// Split only across the largest *fully* clean gap and only if the second
// dispatch avoids at least 1M source pixels. Reuse the verified grid rules
// for both pieces. Never overlap writes into the physical panel, including
// when the lower band must start 8 rows early to end exactly at 3000.
static inline OpdTurnSplit017 opdTurnSplit017(OpdTurnGrid grid, uint64_t rows,
                                              uint32_t mode, uint32_t y0, uint32_t y1,
                                              uint32_t x1) {
    const OpdTurnSplit017 whole{grid, {}, 0u};
    if (mode != 3 || !x1 || x1 > 2120 || y0 >= y1 || y1 > 3000 ||
        grid.x * grid.y <= 1024u || rows == UINT64_MAX || !rows ||
        !(rows & (1ULL << (y0 / 64))) || !(rows & (1ULL << ((y1 - 1) / 64)))) return whole;
    uint64_t gaps = opdRows017(y0, y1) & ~rows;
    uint32_t start = 0, length = 0;
    while (gaps) {
        const uint32_t i = __builtin_ctzll(gaps);
        const uint32_t n = __builtin_ctzll(~(gaps >> i));
        if (n > length) { start = i; length = n; }
        gaps &= ~(((1ULL << n) - 1ULL) << i);
    }
    if (!length || length * 2u * grid.x < 1024u) return whole;
    const auto a = opdRegionGrid(3, 0, y0, x1, start * 64u);
    const auto b = opdRegionGrid(3, 0, (start + length) * 64u, x1, y1);
    const uint32_t before = grid.x * grid.y, after = a.x * a.y + b.x * b.y;
    if (a.row + 32u * a.y > b.row || before < after + 1024u) return whole;
    return {a, b, before - after};
}
#endif

#if OPD_RUNTIME_017
// All four endpoints use the same monotonic host clock. A completion
// interval includes queueing and callbacks, not just shader execution.
struct OpdViewTimes017 {
    uint32_t queueUs, submitUs, finishUs;
    bool late, slow;
};
static inline bool opdViewTimes017(double accepted, double issue, double scheduled,
                                   double finished, OpdViewTimes017 &out) {
    if (!(accepted > 0 && issue >= accepted && scheduled >= issue && finished >= scheduled &&
          finished - accepted < 10.0)) return false;
    out = {uint32_t((issue - accepted) * 1e6 + .5),
           uint32_t((scheduled - issue) * 1e6 + .5),
           uint32_t((finished - scheduled) * 1e6 + .5),
           finished - accepted > 1.0 / 120, finished - accepted > 1.0 / 60};
    return true;
}
#endif
