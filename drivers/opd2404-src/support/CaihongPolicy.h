// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// EPSS L values (19.2 MHz units), qualified on Caihong v1, excluding turbo.
struct Policy {
    unsigned first, count, top, floor, high, threshold, cap;
    unsigned char lut[32];
};
constexpr Policy policies[] = {
    {0,2,17,29,70,255,94,{19,24,29,35,41,47,53,59,65,70,76,82,88,94,100,106,112,118}},
    {5,2,28,26,84,114,141,{26,32,38,44,50,56,62,67,73,78,84,89,95,100,106,111,114,117,121,124,127,131,134,137,141,144,148,151,154}},
    {7,1,30,35,77,110,159,{25,30,35,41,47,53,59,65,71,77,83,89,95,101,106,110,113,117,120,124,127,130,133,137,140,143,146,150,153,156,159}},
    {2,3,31,32,84,114,141,{26,32,38,44,50,56,62,67,73,78,84,89,95,100,106,111,114,117,121,124,127,131,134,137,141,144,148,151,154,157,160,164}},
};
inline unsigned target(const Policy &p, unsigned current, unsigned busy, bool touch, bool warm) {
    unsigned demand = (current * busy + 79) / 80;
    if (demand >= p.threshold) {
        unsigned upper = (current * busy + 94) / 95;
        demand = upper < p.threshold ? p.threshold : upper;
    }
    if (busy >= 90 && demand < p.high) demand = p.high;
    if (touch && !warm && demand < p.high) demand = p.high; else if (touch && p.first == 0 && demand < 65) demand = 65;
    unsigned limit = warm ? p.high : p.cap;
    unsigned row = 0;
    while (row < p.top && p.lut[row+1] <= limit &&
           (p.lut[row] < demand || p.lut[row] < p.floor)) ++row;
    return row;
}
