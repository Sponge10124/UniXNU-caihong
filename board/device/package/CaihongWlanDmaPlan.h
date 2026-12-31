// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include "ArmSmmu4KTableMemory.h"

namespace CaihongWlanDma {
constexpr uint64_t page=4096, begin=0x99000000, bytes=96ull<<20;
constexpr uint64_t maxPa=UINT64_C(1)<<36;
static_assert(!(begin % (2ull<<20)) && !(bytes % (2ull<<20)));
constexpr size_t usedPages=2+bytes/(2ull<<20);
constexpr size_t tablePages=(usedPages+3)&~size_t(3), mapPages=bytes/page, hostAlignment=16384;
static_assert(begin >= 0x98000000ull+page && begin+bytes < 0xb0000000ull-page);
struct Profile { uint32_t id0,id1,id2; unsigned wlanMatches, rootMatches, groupsSeen; };
struct Plan {ArmSmmu4KConfig config; ArmSmmu4KResult result;};
inline bool profile(const Profile &p) {
    return p.id0==0x4c017e6b && p.id1==0x60000047 && p.id2==0x5111 &&
           p.groupsSeen==107 && p.wlanMatches==0 && p.rootMatches==0;
}
inline bool physical(uint64_t base,uint64_t size) {
    return base && ((base|size)&(page-1))==0 && base<maxPa && size && size<=maxPa-base;
}
// Use the real descriptor's physical segments; no guessed frame or arithmetic
// IOVA alias. Some maps report splits (e.g. large UPL), so read ALL offsets.
// Keep sorted ascending IOVA and coalesce only truly consecutive physical spans.
template<class SegmentRead> inline bool gather(SegmentRead read,ArmSmmu4KRange *r,size_t cap,size_t &count){
    count=0;
    if(!r||!cap||cap>mapPages)return false;
    for(uint64_t offset=0;offset<bytes;) {
        uint64_t span=0;
        const auto pa=read(offset,span);
        if(!physical(pa,span)||span>bytes-offset){count=0;return false;}
        for(size_t i=0;i<count;++i) {
            if(pa<r[i].physical+r[i].bytes && r[i].physical<pa+span){count=0;return false;}
        }
        if(count&&r[count-1].physical+r[count-1].bytes==pa)r[count-1].bytes+=span;
        else{
            if(count==cap){count=0;return false;}
            r[count++]={begin+offset,pa,span,ArmSmmu4KRead|ArmSmmu4KWrite,0,2};
        }
        offset+=span;
    }
    return count!=0;
}
inline bool exactRanges(const ArmSmmu4KRange *r,size_t n) {
    if(!r||!n||n>mapPages)return false;
    uint64_t expected=begin;
    for (size_t i=0;i<n;++i) {
        const auto &x=r[i];
        if(x.iova!=expected || !physical(x.physical,x.bytes) || x.bytes>begin+bytes-expected ||
           x.permissions!=(ArmSmmu4KRead|ArmSmmu4KWrite) || x.writeback || x.shareability!=2)return false;
        for(size_t j=0;j<i;++j)
            if (x.physical<r[j].physical+r[j].bytes&&r[j].physical<x.physical+x.bytes)return false;
        expected+=x.bytes;
    }
    return expected==begin+bytes;
}
inline ArmSmmu4KStatus build(const Profile &p,uint64_t tablePa,uint64_t *tables,
                             const ArmSmmu4KRange *r,size_t n,Plan &out) {
    out={};
    if(!profile(p)||!tables||!physical(tablePa,tablePages*page)||!exactRanges(r,n))
        return ArmSmmu4KBadRange;
    Plan q{};
    q.config={32,36,tablePa,mapPages};
    auto st=ArmSmmu4KBuild(&q.config,r,n,tables,tablePages,&q.result);
    if(st!=ArmSmmu4KSuccess)return st;
    if(q.result.table_pages!=usedPages||q.result.leaf_pages!=mapPages||
       q.result.root_physical!=tablePa||q.result.upper_region)
        return ArmSmmu4KStateMismatch;
    out=q;return ArmSmmu4KSuccess;
}
inline ArmSmmu4KStatus audit(const Plan &p,const uint64_t *tables,const ArmSmmu4KRange *r,size_t n){
    if(p.config.input_bits!=32||p.config.output_bits!=36||
       p.config.leaf_budget!=mapPages||!exactRanges(r,n)||
       p.result.root_physical!=p.config.table_physical||p.result.table_pages!=usedPages||
       p.result.leaf_pages!=mapPages||!physical(p.config.table_physical,tablePages*page))
        return ArmSmmu4KBadRange;
    unsigned char visited[tablePages]{};
    ArmSmmu4KTableMemory m{};m.count=1;
    m.pools[0]={tables,p.config.table_physical,tablePages};
    ArmSmmu4KTableIo io{};
    auto st=ArmSmmu4KBindTableMemory(&m,&io);
    if(st!=ArmSmmu4KSuccess)return st;
    const ArmSmmu4KAuditRegion region{r,n,tablePages,tablePages*512,visited,sizeof visited};
    ArmSmmu4KTableAuditResult got{};
    st=ArmSmmu4KAuditTables(&io,&p.config,&p.result,&region,p.result.root_physical,&got);
    if(st!=ArmSmmu4KSuccess)return st;
    return got.complete&&got.table_pages==usedPages&&got.leaf_pages==mapPages ?
        ArmSmmu4KSuccess:ArmSmmu4KStateMismatch;
}
}
