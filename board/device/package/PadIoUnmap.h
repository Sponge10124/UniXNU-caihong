#pragma once
#include <mach/vm_param.h>

// Match osfmk/arm/io_map.c for a register window starting inside a CPU page.
static inline void pad_io_unmap(vm_offset_t addr, vm_size_t size)
{
    vm_offset_t base = trunc_page(addr);
    ml_io_unmap(base, round_page(size + (addr - base)));
}
