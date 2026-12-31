// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "QcomRpmh.h"

// OPD2404 CNSS has no rf_clk binding. A missing optional resource produces no command.
static inline int caihong_wlan_rf_enable(int lookup, uint32_t base, uint32_t *address)
{
    if (!address) return QcomRpmhArgument;
    *address = 0;
    if (lookup == QcomRpmhMissing && !base) return QcomRpmhOk;
    if (lookup != QcomRpmhOk) return lookup;
    if ((base & 0xffff00ffu) != 0x40000u) return QcomRpmhCorrupt;
    *address = base + 4;
    return QcomRpmhOk;
}
