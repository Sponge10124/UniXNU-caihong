// SPDX-License-Identifier: BSD-2-Clause-Patent
// Open-source WCN7850 OPD2404 factory calibration descriptor (replaces prebuilt archive).
#include <stdint.h>
#include "nw_abi.h"

extern "C" int cai_wlan_factory_cal(unsigned bv, unsigned cv, uint32_t b, uint32_t c,
                                    struct nw_factory_fw *bdf, struct nw_factory_fw *reg) {
    (void)bv; (void)cv; (void)b; (void)c;
    if (!bdf || !reg || bdf == reg) return -22;
    *bdf = nw_factory_fw{"bdwlan.elf", 88860};
    *reg = nw_factory_fw{"regdb.bin", 24278};
    return 0;
}
