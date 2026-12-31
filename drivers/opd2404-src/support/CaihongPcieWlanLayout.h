#pragma once
#include <stdint.h>

enum CaiPcieLayoutError {
    CaiPcieValid, CaiPcieInvalid, CaiPcieWrongEndpoint, CaiPcieDmaActive,
    CaiPcieTablesOwned, CaiPcieInvalidBar
};
struct CaiPcieWlanLayout {
    uint32_t sid_slot, sid_entry, sid_controller;
    uint32_t config_target, config_base, config_limit;
    uint32_t mem_base, mem_limit, bridge_mem_window;
    uint32_t endpoint_bar_lo, endpoint_bar_hi, endpoint_bar_size;
};
struct CaiPcieIdleReadback {
    uint32_t chip_id, endpoint_cmd_status, root_cmd_status;
    uint32_t stream_table_entry, stream_route;
    uint32_t atu_memory_ctl2, endpoint_bar_before;
    uint32_t bar_mask_lo, bar_mask_hi;
};
// Plans only the real PCIe0→WCN7850 link. No register accesses. Readbacks
// must come from a reset, inactive RC owned by the board driver, not an
// unqualified blind probe. A plan is not a DMA or power lease.
int cai_pcie0_wcn7850_layout(const struct CaiPcieIdleReadback *,
                           struct CaiPcieWlanLayout *);

int cai_pcie0_mmio_only(const struct CaiPcieIdleReadback *, struct CaiPcieWlanLayout *);
