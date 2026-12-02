#ifndef MAFIA_BOOT_INFO_H
#define MAFIA_BOOT_INFO_H

#include <stddef.h>
#include <stdint.h>

#define BOOT_INFO_MAX_MEMORY_REGIONS 1024U

typedef enum {
    BOOT_MEMORY_USABLE = 0,
    BOOT_MEMORY_RESERVED,
    BOOT_MEMORY_ACPI_RECLAIMABLE,
    BOOT_MEMORY_ACPI_NVS,
    BOOT_MEMORY_BAD,
    BOOT_MEMORY_BOOTLOADER_RECLAIMABLE,
    BOOT_MEMORY_KERNEL_AND_MODULES,
    BOOT_MEMORY_FRAMEBUFFER,
    BOOT_MEMORY_RESERVED_MAPPED,
    BOOT_MEMORY_UNKNOWN
} boot_memory_type_t;

typedef struct {
    uint64_t base;
    uint64_t length;
    boot_memory_type_t type;
} boot_memory_region_t;

/*
 * Generic framebuffer description. address is the virtual address supplied
 * by the boot adapter; size is pitch * height. The framebuffer is not owned
 * by the PMM and must never be freed as ordinary RAM.
 */
typedef struct {
    void *address;
    uint64_t width;
    uint64_t height;
    uint64_t pitch;
    uint64_t size;
    uint16_t bpp;
    uint8_t memory_model;
    uint8_t red_mask_size;
    uint8_t red_mask_shift;
    uint8_t green_mask_size;
    uint8_t green_mask_shift;
    uint8_t blue_mask_size;
    uint8_t blue_mask_shift;
    int available;
} boot_framebuffer_info_t;

/* Stable kernel-facing boot information API. */
uint64_t boot_info_hhdm_offset(void);
uint64_t boot_info_kernel_physical_base(void);
uint64_t boot_info_kernel_virtual_base(void);
uint64_t boot_info_kernel_physical_end(void);
size_t boot_info_memory_region_count(void);
const boot_memory_region_t *boot_info_memory_regions(void);
const boot_framebuffer_info_t *boot_info_framebuffer(void);
int boot_info_is_initialized(void);

#endif
