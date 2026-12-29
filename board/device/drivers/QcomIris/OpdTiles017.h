// SPDX-License-Identifier: BSD-2-Clause-Patent
// 22G100 VTPV HEVC tile messages. Keep the guest tile token opaque. It
// can be a pointer and must never be used for indexing or timestamp math.
#pragma once
#include "VtWire.h"

namespace opdtiles {
using namespace vtwire;

struct Rect {
    uint32_t x, y, w, h;
};

inline bool pair(const uint8_t *m, uint32_t n, uint32_t key, uint32_t type, uint32_t &a, uint32_t &b) {
    Param p;
    if (!param(m, n, key, p) || p.type != type || p.size != 8) return false;
    a = be32(p.value);
    b = be32(p.value + 4);
    return a <= INT32_MAX && b <= INT32_MAX;
}

inline bool dimensions(const uint8_t *m, uint32_t n, uint32_t &w, uint32_t &h) {
    if (!pair(m, n, cc(",twh"), cc("=32s"), w, h)) return false;
    // The guest can ask the encoder to choose both dimensions.
    if (!w && !h) w = h = 512;
#if OPD_RUNTIME_036
    // 22G100 also negotiates e.g. 120x70 and 90x128 thumbnail tiles.
    // Return the actual coded size in TEsa. The source aperture remains
    // in etil and the edge extension below fills the hardware minimum.
    if (w >= 64 && h >= 64 && w <= 4096 && h <= 4096 && !((w | h) & 1)) {
        if (w < 96) w = 96;
        if (h < 96) h = 96;
    }
#endif
    return w >= 96 && h >= 96 && w <= 4096 && h <= 4096 && !((w | h) & 1);
}

#if OPD_RUNTIME_036
// The second HEIF tile stream may carry a single-channel auxiliary image.
// Accept only an explicit 8-bit linear plane, never infer from plane count.
template<class View>
bool mono036(const View &v) {
    return v.planes == 1 && v.format == cc("L008") && v.plane[0].width &&
           v.plane[0].height && v.plane[0].bytesPerRow >= v.plane[0].width;
}
#endif

inline bool parse(const uint8_t *m, uint32_t n, uint32_t w, uint32_t h,
                  Rect &r, int64_t &token, Param &uuid) {
    if (!paramS64(m, n, cc(",til"), token) ||
        !param(m, n, cc(",uui"), uuid) || uuid.size != 16 || uuid.type != cc("=uui") ||
        !pair(m, n, cc(",tio"), cc("=32p"), r.x, r.y) ||
        !pair(m, n, cc(",tia"), cc("=32s"), r.w, r.h)) return false;
    if (!r.w && !r.h) { r.w = w; r.h = h; }
    return r.w && r.h && r.w <= w && r.h <= h && !((r.x | r.y) & 1);
}

// A tile can refer to a subrectangle of a much larger canvas. Limit the
// mapping, check each plane against the allocation, then adjust a local
// view. Never mutate a cached canvas when selecting a different tile.
template<class View>
bool crop(View &v, const Rect &r) {
#if OPD_RUNTIME_036
    const bool mono = mono036(v);
    if (!mono && (v.planes != 2 || (v.format != cc("420v") && v.format != cc("420f")))) return false;
#else
    if (v.planes != 2 || (v.format != cc("420v") && v.format != cc("420f"))) return false;
#endif
    if (!v.base || !v.size || v.size > (256u << 20) || v.base > UINT64_MAX - v.size ||
        !r.w || !r.h ||
        ((r.x | r.y) & 1) || r.w > 4096 || r.h > 4096) return false;
    for (unsigned i = 0; i < v.planes; ++i) {
        auto &p = v.plane[i];
        const uint64_t x = r.x >> i, y = r.y >> i;
        const uint64_t w = (r.w + i) >> i, h = (r.h + i) >> i;
        if (x + w > p.width || y + h > p.height || p.offset >= v.size ||
            p.bytesPerRow < ((x + w) << i) || p.bytesPerRow > v.size) return false;
        const uint64_t last = p.offset + (y + h - 1) * p.bytesPerRow + ((x + w) << i);
        if (last > v.size) return false;
        p.offset += y * p.bytesPerRow + r.x;
        p.width = w;
        p.height = h;
    }
    return true;
}

#if OPD_RUNTIME_036
// Called on a cropped, private copy only. Keep one mapping for both
// planes, but don't prepare/map every page of the original full canvas
// for every 512x512 tile. Preserve the caller's initial page alignment.
template<class View>
bool window036(View &v) {
    if (!v.base || !v.size || v.size > (256u << 20) || v.base > UINT64_MAX - v.size ||
        (v.planes != 2 && !mono036(v))) return false;
    uint64_t first = v.size, end = 0;
    for (unsigned i = 0; i < v.planes; ++i) {
        const auto &p = v.plane[i];
        if (!p.width || !p.height || p.width > 4096 || p.height > 4096 ||
            p.offset >= v.size || p.bytesPerRow < (p.width << i) || p.bytesPerRow > v.size) return false;
        const uint64_t limit = p.offset + (p.height - 1) * p.bytesPerRow + (p.width << i);
        if (limit > v.size) return false;
        if (p.offset < first) first = p.offset;
        if (limit > end) end = limit;
    }
    constexpr uint64_t mask = 16383;
    first &= ~mask;
    end = (end + mask) & ~mask;
    if (end > v.size) end = v.size;
    v.base += first;
    v.size = end - first;
    for (unsigned i = 0; i < v.planes; ++i) v.plane[i].offset -= first;
    return true;
}
#endif

// The final partial tile has the same coded size and hvcC as the interior.
// Repeat the last luma pixel / UV pair and row into its right/bottom edge.
template<class View>
bool copy(const View &v, const uint8_t *src, uint8_t *dst, uint64_t capacity, uint32_t stride, uint32_t rows) {
    const uint64_t luma = uint64_t(stride) * rows;
    if (!src || !dst || !stride || !rows || ((stride | rows) & 1) ||
        luma > capacity || luma / 2 > capacity - luma) return false;
#if OPD_RUNTIME_036
    const bool mono = mono036(v);
    if (!mono && v.planes != 2) return false;
#endif
    for (unsigned i = 0; i < 2; ++i) {
#if OPD_RUNTIME_036
        if (mono && i) {
            memset(dst, 128, luma / 2);
            break;
        }
#endif
        const auto &p = v.plane[i];
        if (!p.width || !p.height || p.width > (stride >> i) || p.height > (rows >> i)) return false;
        const uint32_t bytes = uint32_t(p.width) << i;
        for (unsigned y = 0; y < (rows >> i); ++y, dst += stride) {
            if (y >= p.height) { memcpy(dst, dst - stride, stride); continue; }
            const uint8_t *row = src + p.offset + y * p.bytesPerRow;
            if (v.format == cc("420f")
#if OPD_RUNTIME_036
                || mono
#endif
            ) {
                // Photo canvases can be full-range. Iris is configured
                // for video range, including centred chroma and black 16.
                for (unsigned x = 0; x < bytes; ++x)
                    dst[x] = uint8_t(16 + (row[x] * (i ? 224 : 219) + 127) / 255);
            } else memcpy(dst, row, bytes);
            for (unsigned x = bytes; x < stride; ++x) dst[x] = dst[x - (1u << i)];
        }
    }
    return true;
}

inline int attributes(Plist &p, uint32_t w, uint32_t h, bool canvas) {
    const int fmt = p.integer(cc("420v"));
    const int keys[] = {p.string("PixelFormatType"), p.string("IOSurfaceProperties"),
                        p.string("Width"), p.string("Height")};
    const int vals[] = {p.array(&fmt, 1), p.dict(nullptr, nullptr, 0), p.integer(w), p.integer(h)};
    return p.dict(keys, vals, canvas ? 2 : 4);
}

inline int requirements(Plist &p) {
    const int keys[] = {p.string("HorizontalOffsetAlignment"), p.string("VerticalOffsetAlignment"),
                        p.string("EncoderCanClipEdges"), p.string("EncoderSupportsSourcePadding"),
                        p.string("MinimumTileWidth"), p.string("MinimumTileHeight"),
                        p.string("MaximumTileWidth"), p.string("MaximumTileHeight"),
                        p.string("TileWidthPixelAlignment"), p.string("TileHeightPixelAlignment")};
    const int vals[] = {p.integer(2), p.integer(2), p.boolean(true), p.boolean(true),
                        p.integer(96), p.integer(96), p.integer(4096), p.integer(4096),
                        p.integer(2), p.integer(2)};
    return p.dict(keys, vals, sizeof(keys) / sizeof(keys[0]));
}

inline void reply(Writer &w, const uint8_t *uuid, uint64_t request, int32_t error) {
    w.header(cc("etil"), FlagReply, uuid, request);
    w.s32(cc(",err"), error);
    w.u32(cc(",efl"), error ? 0 : 1);
}

} // namespace opdtiles
