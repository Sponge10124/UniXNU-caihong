#pragma once
// Active touch only. Keep the original LUT, cap, warm policy and idle cadence.
inline unsigned scrollRow(const Policy &p, unsigned current, unsigned busy,
                          bool touch, bool warm, bool enabled) {
    unsigned row=target(p,current,busy,touch,warm);
    if (!enabled || !touch || warm || busy < 80) return row;
    // Retain 20% headroom during gestures instead of the sustained-load 5%.
    unsigned demand=(current*busy+79)/80;
    if (p.threshold<=p.cap && demand<p.threshold) demand=p.threshold;
    while (row<p.top && p.lut[row]<demand && p.lut[row+1]<=p.cap) ++row;
    return row;
}
inline unsigned scrollPeriod(bool enabled, bool touch, bool warm) {
    return enabled && touch && !warm ? 8u : 20u;
}
// Count milliseconds so faster sampling cannot shorten the original 4 x 20 ms hold.
inline bool scrollChange(unsigned &lower, unsigned next, unsigned vote, bool warm, unsigned period) {
    if (next>=vote || warm) return true;
    lower+=period;
    return lower>=80;
}
