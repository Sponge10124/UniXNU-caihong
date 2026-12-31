// A full-resolution gallery snapshot and a separately downsampled home
// preview can share a row. Work in the current draw's pixel space only.
#pragma once
#include <stdint.h>
#include <string.h>
namespace opdpreview039 {
struct Card {
    float x, y, w, h;
    bool beside(const Card &home) const {
        // Two aligned, equally scaled cards, lock on the left. Never use a
        // card from a previous frame or from a different encoder.
        const float gap = home.x - x - w;
        return w > 0 && home.w > 0 && gap >= 0 && gap < w / 8 &&
            __builtin_fabsf(y-home.y) <= 1 && __builtin_fabsf(w-home.w) <= 1 &&
            __builtin_fabsf(h-home.h) <= 1;
    }
};

#if OPD_RUNTIME_040
// Only an offset into this command buffer's own allocation, never a client pointer.
struct Pending {
    Card card;
    uintptr_t batch;
    uint64_t token, gen, offset;
};
#endif
inline bool measured(const Card &lock) {
    return lock.w>=532 && lock.w<=536 && lock.h>=376 && lock.h<=380;
}

inline bool rectangle(const uint8_t *v, uint64_t bytes, const uint32_t idx[6], Card &out) {
    if (!v || bytes < 192 || !idx) return false;
    float x[2]{}, y[2]{};
    unsigned mx=0, my=0, tri[2]{}, seen=0;
    for (unsigned k=0; k<6; ++k) {
        const unsigned i = idx[k];
        if (i>=4) return false;
        float a[2], uv[2];
        memcpy(a, v+48*i, sizeof(a));
        memcpy(uv, v+48*i+16, sizeof(uv));
        if (!(a[0]>=0 && a[0]<=3000 && a[1]>=0 && a[1]<=2120) ||
            (uv[0]!=0 && uv[0]!=1) || (uv[1]!=0 && uv[1]!=1)) return false;
        const unsigned u=uv[0]==1, t=uv[1]==1;
        if (((mx & (1u<<u)) && x[u]!=a[0]) || ((my & (1u<<t)) && y[t]!=a[1])) return false;
        x[u]=a[0]; y[t]=a[1]; mx|=1u<<u; my|=1u<<t;
        seen |= 1u<<i;
        tri[k/3] |= 1u<<(u + 2*t);
    }
    const unsigned edge=tri[0]&tri[1];
    if (seen!=15 || (tri[0]|tri[1])!=15 || !(edge==6 || edge==9)) return false;
    const float w=x[1]-x[0],h=y[1]-y[0];
    // Require reciprocal aspect within one pixel of rounding at each edge.
    if (!(w>0 && h>0 && w<1500 && __builtin_fabsf(h-w*2120.f/3000.f)<=2.f)) return false;
    out={x[0],y[0],w,h};
    return true;
}

inline unsigned pose(unsigned tag, bool malformed, const Card &lock, const Card &home) {
    if (malformed || lock.w<=0) return 0;
    if (tag) return tag==3 || tag==4 ? tag : 0;
    // 22G100, matched pair at the size measured in both landscape captures.
    // Never infer orientation from dimensions of a standalone photo.
    return measured(lock) && lock.beside(home) ? 3 : 0;
}
}
