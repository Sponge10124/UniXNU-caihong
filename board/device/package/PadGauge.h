// SPDX-License-Identifier: BSD-2-Clause-Patent
// PadBattery.cpp, d573282f. PMIC GLINK reports centi-C, powerd reads deci-K.
// Only feed this helper values that have passed ShengBattmgr's range checks.
#pragma once
#include <stdint.h>
namespace cai_gauge {
constexpr uint32_t deciKelvin(int32_t centiC) {
    return uint32_t((centiC + 27315) / 10);
}
constexpr bool charging(bool present,bool connected,int status,int32_t cellMicroamps) {
    return present && connected && status==1 && cellMicroamps<0;
}
constexpr unsigned health(uint32_t full,uint32_t design) {
    if (!full || !design) return 0;
    const uint64_t pct=(uint64_t(full)*100ULL + design/2ULL)/design;
    return pct>100 ? 100u : unsigned(pct);
}
}
