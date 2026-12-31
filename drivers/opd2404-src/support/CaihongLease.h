#pragma once
// Only abandon a silent link after repeated DHCP attempts, never a static-IP station.
static inline bool caiLeaseStalled(unsigned long long age, unsigned attempts, unsigned rx, unsigned recoveries){
    return age>=20000 && attempts>=3 && rx==0 && recoveries<3;
}
