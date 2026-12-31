// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "CaihongWcnVrmCatalog.h"
#include "QcomRpmh.h"
using namespace CaihongWcnVrm;
extern "C" int cai_wcn_vrm_read_catalog(const uint8_t *copy,size_t bytes,Catalog *resolved) {
    if(!resolved)return BadBuffer;
    *resolved={};
    if(!copy || bytes!=0x20000)return BadBuffer;
    Catalog found{};
    for(size_t i=0;i<count;++i) {
        QcomRpmhResource r{};
        if(qcom_cmd_db_find(copy,bytes,rails[i].name,&r)!=QcomRpmhOk)return MissingRail;
        if(!isVrmBase(r.address))return WrongAccelerator;
        for(size_t j=0;j<i;++j)if(found.address[j]==r.address)return Alias;
        found.address[i]=r.address;
    }
    *resolved=found;return Ok;
}
extern "C" uint32_t cai_wcn_vrm_read_key(const Catalog *resolved,size_t rail,unsigned field) {
    if(!resolved||rail>=count||field>Mode||!isVrmBase(resolved->address[rail]))return 0;
    return resolved->address[rail]+4u*field;
}

extern "C" int cai_wcn_pcie_catalog(const uint8_t *copy,size_t bytes,Path *out){
    if(!out)return BadBuffer;
    *out={};
    if(!copy||bytes!=0x20000)return BadBuffer;
    Path temp{};
    unsigned i=0;
    for(const auto &name:pathNames){
        QcomRpmhResource r{};
        if(qcom_cmd_db_find(copy,bytes,name,&r)!=QcomRpmhOk)return MissingRail;
        if((r.address&0xffff0003u)!=0x50000u)return WrongAccelerator;
        for(unsigned j=0;j<i;++j)if(r.address==temp.address[j])return Alias;
        temp.address[i++]=r.address;
    }
    *out=temp;
    return Ok;
}
