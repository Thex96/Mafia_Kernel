#ifndef MAFIA_BOOT_INFO_INTERNAL_H
#define MAFIA_BOOT_INFO_INTERNAL_H

#include <boot_info.h>

typedef struct {
    uint64_t hhdm_offset;
    uint64_t kernel_physical_base;
    uint64_t kernel_virtual_base;
    uint64_t kernel_physical_end;
    const boot_memory_region_t *memory_regions;
    size_t memory_region_count;
    boot_framebuffer_info_t framebuffer;
} boot_info_snapshot_t;

int boot_info_publish(const boot_info_snapshot_t *snapshot);

#endif
