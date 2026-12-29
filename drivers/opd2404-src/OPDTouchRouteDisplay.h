// SPDX-License-Identifier: BSD-2-Clause-Patent
// Tiny read-only status line for the diagnostic copy-panel build. Use the
// existing console glyphs and only write the completed physical scanout.
#pragma once
#include "Font.h"
static inline bool opdRouteDisplay(uintptr_t base, uint64_t bytes, unsigned width,
                                   unsigned height, const char *line, unsigned len, unsigned rowIndex=0) {
    static const uint64_t glyphs[] = GLYPH_FONT;
    if (!base || base % 4 || width != 3000 || height != 2120 ||
        bytes != uint64_t(width) * height * 4 || !len || len > 150 || !line || rowIndex>3) return false;
    const unsigned scale = len <= 76 ? 6 : len <= 92 ? 5 : len <= 116 ? 4 : 3;
    const unsigned left = (width - (len + 2) * 6 * scale) / 2;
    volatile uint32_t *panel = reinterpret_cast<volatile uint32_t *>(base);
    for (unsigned y = 0; y < 14 * scale; ++y) {
        volatile uint32_t *dst = panel + (128 + rowIndex*88 + y) * width + left;
        const unsigned row = y / scale;
        for (unsigned i = 0; i < len + 2; ++i) {
            const unsigned c = (i && i <= len) ? (unsigned char)line[i-1] : ' ';
            const uint64_t glyph = glyphs[(c >= 32 && c <= 126 ? c : '?') - 32];
            const unsigned bits = row < 6 ? unsigned(glyph >> (32 + row*5)) :
                                  row < 12 ? unsigned(glyph >> ((row - 6)*5)) : 0;
            for (unsigned col = 0; col < 6; ++col) {
                const uint32_t pixel = col < 5 && (bits & (1u << col)) ? 0xffa7ffcf : 0xff071824;
                for (unsigned k = 0; k < scale; ++k) *dst++ = pixel;
            }
        }
    }
    return true;
}
