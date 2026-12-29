#pragma once
// Catch an isolated burst from a widget update or app transition before
// waiting for a missed latch. recent is a 4-bit GPU submit history. One
// new bit following three quiet intervals cannot extend a continuous run.
static inline bool opdUiBurst(bool asleep, bool gaming, int activeHz, unsigned recent,
                              unsigned submits, unsigned maxBusy, unsigned gpuBusy) {
    return !asleep && !gaming && activeHz >= 90 && recent == 1 &&
           submits >= 2 && maxBusy >= 150 && gpuBusy < 80;
}

static inline unsigned opdPollMs(bool asleep, bool fast, bool watch) {
    return asleep ? 100 : (fast || watch ? 8 : 16);
}
