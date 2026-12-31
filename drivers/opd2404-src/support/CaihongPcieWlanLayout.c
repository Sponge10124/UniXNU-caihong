#include "CaihongPcieWlanLayout.h"

// Reg windows /soc/qcom,pcie@1c00000 from the archived Caihong DTB
// (SHA256 1bc30046…48). Its iommu-map maps RC RID 0 -> 0x1400 and
// endpoint RID 0x100 -> 0x1401. Runtime board status is not inferred from it.
static const uint32_t kConfigBase = 0x60100000u, kConfigSize = 0x00100000u;
static const uint32_t kMemBase = 0x60300000u, kMemSize = 0x03d00000u;
static const unsigned kEndpointBus = 1, kRootSid = 0x1400;

static unsigned sid_hash(uint16_t rid)
{
    // PCIe PARF table: CRC8 poly 7, higher RID byte first. Same SM8650
    // ordering used by the working qvanise/TB710FU endpoint; not SM8550 MMIO.
    unsigned crc = 0;
    for (int shift = 8; shift >= 0; shift -= 8) {
        crc ^= (rid >> shift) & 0xff;
        for (unsigned i=0;i<8;++i)
            crc = ((crc<<1) ^ ((crc & 0x80) ? 0x07 : 0)) & 0xff;
    }
    return crc;
}

static int layout(int mmioOnly,const struct CaiPcieIdleReadback *s,
                           struct CaiPcieWlanLayout *out)
{
    if (!out)return CaiPcieInvalid;
    const struct CaiPcieWlanLayout zero = {0};
    *out = zero;
    if (!s)return CaiPcieInvalid;
    if (s->chip_id != 0x110717cb)
        return CaiPcieWrongEndpoint;
    const unsigned ep = s->endpoint_cmd_status & 0xffff, rc = s->root_cmd_status & 0xffff;
    if (ep == 0xffff || rc == 0xffff || (ep & 7) || (rc & 4))
        return CaiPcieDmaActive;
    // Never clear somebody else's SID table or iATU region. A root that
    // already installs the same-looking route must be adopted separately.
    if (mmioOnly && (s->stream_route != 1 || (rc & 7)))return CaiPcieTablesOwned;
    if ((!mmioOnly && s->stream_table_entry != 0) || s->stream_route == UINT32_MAX ||
        !(s->stream_route & 1) || (s->atu_memory_ctl2 & 0x80000000u))
        return CaiPcieTablesOwned;
    if ((s->endpoint_bar_before & 7) != 4 || (s->bar_mask_lo & 15) != (s->endpoint_bar_before & 15))
        return CaiPcieInvalidBar;
    const uint64_t mask = ((uint64_t)s->bar_mask_hi << 32) | (s->bar_mask_lo & ~15u);
    const uint64_t bytes = ~mask + 1;
    if (bytes < 0x200000 || (bytes & (bytes-1)) || bytes > kMemSize)
        return CaiPcieInvalidBar;
    const uint64_t addr = (kMemBase + bytes - 1) & ~(bytes - 1);
    if (addr < kMemBase || addr > (uint64_t)kMemBase+kMemSize-bytes)
        return CaiPcieInvalidBar;
    const uint16_t rid = (uint16_t)(kEndpointBus << 8);
    const uint32_t limit = kMemBase + kMemSize - 1;
    *out = (struct CaiPcieWlanLayout) {
        .sid_slot = sid_hash(rid), .sid_entry = ((uint32_t)rid << 16) | (1u << 8),
        .sid_controller = kRootSid + 1, .config_target = kEndpointBus << 24,
        .config_base = kConfigBase, .config_limit = kConfigBase + kConfigSize - 1,
        .mem_base = kMemBase, .mem_limit = limit,
        .bridge_mem_window = (limit & 0xfff00000) | ((kMemBase >> 16) & 0xfff0),
        .endpoint_bar_lo = (uint32_t)addr | (s->endpoint_bar_before & 15),
        .endpoint_bar_hi = 0, .endpoint_bar_size = (uint32_t)bytes
    };
    if (mmioOnly)out->sid_slot=out->sid_entry=out->sid_controller=0;
    return CaiPcieValid;
}

int cai_pcie0_wcn7850_layout(const struct CaiPcieIdleReadback *s, struct CaiPcieWlanLayout *out){
    return layout(0,s,out);
}
int cai_pcie0_mmio_only(const struct CaiPcieIdleReadback *s, struct CaiPcieWlanLayout *out){
    return layout(1,s,out);
}
