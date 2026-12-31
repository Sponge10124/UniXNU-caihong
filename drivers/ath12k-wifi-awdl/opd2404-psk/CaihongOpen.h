#pragma once
static inline int cai_bss_fresh(unsigned age_ms){return age_ms<60000;}
// Only a password-free, explicitly selected infrastructure network is eligible.
static inline int cai_open_eligible(unsigned caps,unsigned key_bytes,unsigned age_ms){
    return (caps & 0x13u)==1 && !key_bytes && cai_bss_fresh(age_ms);
}
