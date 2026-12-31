#pragma once
#include <stdint.h>
namespace CaiRoute {
// Caller has cold-reset this private PCIe0 controller and checked both commands.
template<class Port> bool install(Port &p){
    if(!p.idle() || p.route()!=1 || !p.isolated())return false;
    uint32_t prior[256];
    for(unsigned i=0;i<256;++i){
        prior[i]=p.read(i);
        if(prior[i]==UINT32_MAX)return false;
    }
    if(!p.idle() || p.route()!=1)return false;
    constexpr unsigned slot=0x15, value=0x01000100;
    for(unsigned i=0;i<256;++i)p.write(i,i==slot?value:0);
    auto matches=[&](){
        for(unsigned i=0;i<256;++i)if(p.read(i)!=(i==slot?value:0))return false;
        return true;
    };
    if(matches() && p.idle() && p.route()==1 && p.isolated()){
        p.route(0);
        if(!p.route() && matches() && p.idle() && p.isolated())return true;
    }
    if(!p.idle())return false;
    p.route(1);
    if(p.route()==1)for(unsigned i=0;i<256;++i)p.write(i,prior[i]);
    return false;
}
}
