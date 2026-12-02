#include <stdint.h>
#include <stddef.h>
#include <limine.h>
#include <boot_info.h>
#include <boot_info_internal.h>
#include <limine_adapter.h>

extern volatile struct limine_hhdm_request hhdm_request;
extern volatile struct limine_memmap_request memmap_request;
extern volatile struct limine_executable_address_request executable_address_request;
extern volatile struct limine_framebuffer_request framebuffer_request;
extern char __kernel_start[];
extern char __kernel_end[];

#define PAGE_SIZE 4096ULL

static boot_memory_region_t adapted_regions[BOOT_INFO_MAX_MEMORY_REGIONS];

static int is_canonical(uint64_t address)
{
    uint64_t upper = address >> 48;
    return ((address & (1ULL << 47)) == 0) ? upper == 0 : upper == 0xffff;
}

static boot_memory_type_t adapt_memory_type(uint64_t type)
{
    switch (type) {
        case LIMINE_MEMMAP_USABLE: return BOOT_MEMORY_USABLE;
        case LIMINE_MEMMAP_RESERVED: return BOOT_MEMORY_RESERVED;
        case LIMINE_MEMMAP_ACPI_RECLAIMABLE: return BOOT_MEMORY_ACPI_RECLAIMABLE;
        case LIMINE_MEMMAP_ACPI_NVS: return BOOT_MEMORY_ACPI_NVS;
        case LIMINE_MEMMAP_BAD_MEMORY: return BOOT_MEMORY_BAD;
        case LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE:
            return BOOT_MEMORY_BOOTLOADER_RECLAIMABLE;
        case LIMINE_MEMMAP_EXECUTABLE_AND_MODULES:
            return BOOT_MEMORY_KERNEL_AND_MODULES;
        case LIMINE_MEMMAP_FRAMEBUFFER: return BOOT_MEMORY_FRAMEBUFFER;
        case LIMINE_MEMMAP_RESERVED_MAPPED: return BOOT_MEMORY_RESERVED_MAPPED;
        default: return BOOT_MEMORY_UNKNOWN;
    }
}

static int adapt_memmap(const struct limine_memmap_response *response,
                        size_t *count_out)
{
    if (response == NULL || response->entries == NULL ||
        response->entry_count == 0 ||
        response->entry_count > BOOT_INFO_MAX_MEMORY_REGIONS)
        return 0;

    for (uint64_t i = 0; i < response->entry_count; ++i) {
        const struct limine_memmap_entry *entry = response->entries[i];
        boot_memory_region_t *out = &adapted_regions[i];

        if (entry == NULL || entry->length == 0 ||
            entry->length > UINT64_MAX - entry->base)
            return 0;

        if (i != 0) {
            const boot_memory_region_t *previous = &adapted_regions[i - 1];
            if (entry->base < previous->base + previous->length)
                return 0;
        }

        out->base = entry->base;
        out->length = entry->length;
        out->type = adapt_memory_type(entry->type);

        if ((out->type == BOOT_MEMORY_USABLE ||
             out->type == BOOT_MEMORY_BOOTLOADER_RECLAIMABLE) &&
            ((out->base & (PAGE_SIZE - 1)) != 0 ||
             (out->length & (PAGE_SIZE - 1)) != 0))
            return 0;
    }

    *count_out = (size_t)response->entry_count;
    return 1;
}

static int adapt_framebuffer(boot_framebuffer_info_t *out)
{
    struct limine_framebuffer_response *response;
    struct limine_framebuffer *fb;
    uint64_t bytes_per_pixel;
    uint64_t minimum_pitch;

    if (out == NULL || framebuffer_request.response == NULL)
        return 0;

    response = framebuffer_request.response;
    if (response->framebuffer_count == 0 || response->framebuffers == NULL ||
        response->framebuffers[0] == NULL)
        return 0;

    fb = response->framebuffers[0];
    if (fb->address == NULL ||
        !is_canonical((uint64_t)(uintptr_t)fb->address) ||
        fb->width == 0 || fb->height == 0 ||
        (fb->bpp != 24 && fb->bpp != 32) ||
        fb->memory_model != LIMINE_FRAMEBUFFER_RGB)
        return 0;

    bytes_per_pixel = (fb->bpp + 7U) / 8U;
    if (fb->width > UINT64_MAX / bytes_per_pixel)
        return 0;
    minimum_pitch = fb->width * bytes_per_pixel;

    if (fb->pitch < minimum_pitch ||
        fb->height > UINT64_MAX / fb->pitch)
        return 0;

    out->address = fb->address;
    out->width = fb->width;
    out->height = fb->height;
    out->pitch = fb->pitch;
    out->size = fb->pitch * fb->height;
    out->bpp = fb->bpp;
    out->memory_model = fb->memory_model;
    out->red_mask_size = fb->red_mask_size;
    out->red_mask_shift = fb->red_mask_shift;
    out->green_mask_size = fb->green_mask_size;
    out->green_mask_shift = fb->green_mask_shift;
    out->blue_mask_size = fb->blue_mask_size;
    out->blue_mask_shift = fb->blue_mask_shift;
    out->available = 1;
    return 1;
}

int limine_adapter_init(void)
{
    struct limine_hhdm_response *hhdm;
    struct limine_memmap_response *memmap;
    struct limine_executable_address_response *executable;
    boot_info_snapshot_t snapshot = {0};
    uint64_t linker_start, linker_end, image_size;
    size_t region_count = 0;

    if (boot_info_is_initialized() ||
        hhdm_request.response == NULL ||
        memmap_request.response == NULL ||
        executable_address_request.response == NULL)
        return 0;

    hhdm = hhdm_request.response;
    memmap = memmap_request.response;
    executable = executable_address_request.response;

    if (hhdm->offset == 0 || !is_canonical(hhdm->offset) ||
        (hhdm->offset & (PAGE_SIZE - 1)) != 0 ||
        !adapt_memmap(memmap, &region_count))
        return 0;

    linker_start = (uint64_t)(uintptr_t)__kernel_start;
    linker_end = (uint64_t)(uintptr_t)__kernel_end;
    if (linker_end <= linker_start ||
        executable->virtual_base != linker_start)
        return 0;

    image_size = linker_end - linker_start;
    if (image_size > UINT64_MAX - executable->physical_base)
        return 0;

    snapshot.hhdm_offset = hhdm->offset;
    snapshot.kernel_physical_base = executable->physical_base;
    snapshot.kernel_virtual_base = executable->virtual_base;
    snapshot.kernel_physical_end = executable->physical_base + image_size;
    snapshot.memory_regions = adapted_regions;
    snapshot.memory_region_count = region_count;

    /* A missing or unsupported framebuffer does not prevent serial boot. */
    if (!adapt_framebuffer(&snapshot.framebuffer))
        snapshot.framebuffer.available = 0;

    return boot_info_publish(&snapshot);
}
