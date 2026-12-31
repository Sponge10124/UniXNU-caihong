#pragma once
// OPD2404 project 23926, OnePlus CNSS qmi.c:590,728,791.
// The absent board TLV has a distinct stock profile. Keep the raw validity flags.
constexpr bool caiOdmProfile(unsigned bv,unsigned cv,unsigned b,unsigned c){
    return bv==0 && cv==2 && b==0xff && c==2;
}
static_assert(caiOdmProfile(0,2,255,2) && !caiOdmProfile(1,2,255,2) &&
    !caiOdmProfile(0,0,255,2) && !caiOdmProfile(0,2,254,2) && !caiOdmProfile(0,2,255,0x12));
