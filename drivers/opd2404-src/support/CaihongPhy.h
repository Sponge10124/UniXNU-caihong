#pragma once
// ath12k wmi_phy_mode -> Apple80211 PHY mode.
static inline unsigned cai_phy(unsigned mode) {
    if (mode==0) return 2;
    if (mode==2) return 4;
    if (mode<=3) return 8;
    if (mode<=7) return 0x10;
    if (mode<=15) return 0x80;
    if (mode<=23) return 0x100;
    return mode<=32 ? 0x200 : 0;
}
