
#ifndef MAFIA_BOOT_INFO_H
#define MAFIA_BOOT_INFO_H

#include <stddef.h>
#include <stdint.h>

#define BOOT_INFO_MAX_MEMORY_REGIONS 1024

typedef enum {
    BOOT_MEMORY_USABLE = 0,
    BOOT_MEMORY_RESERVED = 1,
    BOOT_MEMORY_ACPI_RECLAIMABLE = 2,
    BOOT_MEMORY_ACPI_NVS = 3,
    BOOT_MEMORY_BAD = 4,
    BOOT_MEMORY_BOOTLOADER_RECLAIMABLE = 5,
    BOOT_MEMORY_KERNEL_AND_MODULES = 6,
    BOOT_MEMORY_FRAMEBUFFER = 7,
    BOOT_MEMORY_RESERVED_MAPPED = 8
} boot_memory_type_t;

typedef struct {
    uint64_t base;
    uint64_t length;
    boot_memory_type_t type;
} boot_memory_region_t;

int boot_info_init(void);

uint64_t boot_info_hhdm_offset(void);
uint64_t boot_info_kernel_physical_base(void);
uint64_t boot_info_kernel_virtual_base(void);
uint64_t boot_info_kernel_physical_end(void);

size_t boot_info_memory_region_count(void);
const boot_memory_region_t *boot_info_memory_regions(void);

#endif
