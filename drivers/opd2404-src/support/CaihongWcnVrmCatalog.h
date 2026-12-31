// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>
namespace CaihongWcnVrm {
// OnePlus 23926 stock CNSS voltage requirements. The owner has NOT been
// obtained. No RPMh access, mode vote or interpretation of a raw response.
// Peer consumers confirmed by exact OnePlus 23926 BT DTS and eUSB2 repeater.
struct Rail {char name[8]; unsigned millivolts; bool sharesBluetooth; bool sharesUsbRepeater;};
inline constexpr Rail rails[]={
    {"smpi4",940,false,false}, {"ldob15",1800,true,true}, {"smpc2",976,false,false},
    {"smpc3",916,true,false}, {"ldoc3",1200,true,false}, {"smpc1",1316,true,false},
    {"smpc6",1864,true,false}
};
constexpr size_t count=sizeof(rails)/sizeof(rails[0]);
enum Field : unsigned { Voltage, Enable, Mode };
struct Catalog {uint32_t address[count];};
enum Result : int { Ok, BadBuffer, MissingRail, WrongAccelerator, Alias };
constexpr bool isVrmBase(uint32_t a) { return (a&0xffff000fu)==0x00040000u; }
}
// Accept only the incumbent ADSP's already copied CmdDB buffer at its exact
// size. No MMIO transport included and no callback accepts arbitrary input IDs.
extern "C" int cai_wcn_vrm_read_catalog(const uint8_t *,size_t,CaihongWcnVrm::Catalog *);
extern "C" uint32_t cai_wcn_vrm_read_key(const CaihongWcnVrm::Catalog *,size_t,unsigned);

namespace CaihongWcnVrm {
inline constexpr char pathNames[][4]={"SN4","SH1","SH0","MC0","ACV"};
struct Path {uint32_t address[sizeof(pathNames)/sizeof(pathNames[0])];};
}
extern "C" int cai_wcn_pcie_catalog(const uint8_t *,size_t,CaihongWcnVrm::Path *);
