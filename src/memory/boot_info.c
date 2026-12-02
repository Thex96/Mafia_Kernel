#include <stdint.h>
#include <stddef.h>
#include <boot_info.h>
#include <limine.h>

/*
 * Limine requests are defined in entry.c.
 * They have external linkage so this module can access them.
 */
extern volatile struct limine_hhdm_request hhdm_request;
extern volatile struct limine_memmap_request memmap_request;
extern volatile struct limine_executable_address_request executable_address_request;

/* Linker-provided kernel boundaries. */
extern char __kernel_start[];
extern char __kernel_end[];

#define PAGE_SIZE 4096ULL

static boot_memory_region_t memory_regions[BOOT_INFO_MAX_MEMORY_REGIONS];
static size_t memory_region_count = 0;

static uint64_t hhdm_offset = 0;
static uint64_t kernel_physical_base = 0;
static uint64_t kernel_virtual_base = 0;
static uint64_t kernel_physical_end = 0;

static int is_protected_memory(uint64_t type)
{
    return type == LIMINE_MEMMAP_USABLE ||
           type == LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE;
}

static int validate_memory_map(
    const struct limine_memmap_response *response)
{
    if (response == NULL || response->entries == NULL)
    {
        return 0;
    }

    if (response->entry_count == 0 ||
        response->entry_count > BOOT_INFO_MAX_MEMORY_REGIONS)
    {
        return 0;
    }

    uint64_t previous_base = 0;

    for (uint64_t i = 0; i < response->entry_count; i++)
    {
        const struct limine_memmap_entry *entry =
            response->entries[i];

        if (entry == NULL || entry->length == 0)
        {
            return 0;
        }

        if (entry->length > UINT64_MAX - entry->base)
        {
            return 0;
        }

        if (i > 0 && entry->base < previous_base)
        {
            return 0;
        }

        if (is_protected_memory(entry->type))
        {
            if ((entry->base % PAGE_SIZE) != 0 ||
                (entry->length % PAGE_SIZE) != 0)
            {
                return 0;
            }
        }

        previous_base = entry->base;
    }

    /*
     * Limine guarantees that usable and bootloader-reclaimable
     * entries do not overlap other memory-map entries.
     * Verify that guarantee before trusting these regions.
     */
    for (uint64_t i = 0; i < response->entry_count; i++)
    {
        const struct limine_memmap_entry *a =
            response->entries[i];

        if (!is_protected_memory(a->type))
        {
            continue;
        }

        uint64_t a_end = a->base + a->length;

        for (uint64_t j = 0; j < response->entry_count; j++)
        {
            if (i == j)
            {
                continue;
            }

            const struct limine_memmap_entry *b =
                response->entries[j];

            uint64_t b_end = b->base + b->length;

            if (a->base < b_end && b->base < a_end)
            {
                return 0;
            }
        }
    }

    return 1;
}

int boot_info_init(void)
{
    /*
     * Validate that all required Limine responses exist.
     */
    if (hhdm_request.response == NULL ||
        memmap_request.response == NULL ||
        executable_address_request.response == NULL)
    {
        return 0;
    }

    struct limine_hhdm_response *hhdm =
        hhdm_request.response;

    struct limine_memmap_response *memmap =
        memmap_request.response;

    struct limine_executable_address_response *executable =
        executable_address_request.response;

    if (!validate_memory_map(memmap))
    {
        return 0;
    }

    /*
     * Validate the relationship between the linker symbols
     * and the executable address information supplied by Limine.
     */
    uint64_t linker_kernel_start = (uint64_t)(uintptr_t)__kernel_start;
    uint64_t linker_kernel_end = (uint64_t)(uintptr_t)__kernel_end;

    if (linker_kernel_end < linker_kernel_start)
    {
        return 0;
    }

    if (executable->virtual_base != linker_kernel_start)
    {
        return 0;
    }

    uint64_t kernel_image_size =
        linker_kernel_end - linker_kernel_start;

    if (kernel_image_size == 0 ||
        kernel_image_size > UINT64_MAX - executable->physical_base)
    {
        return 0;
    }

    /*
     * Copy Limine's memory map into kernel-owned storage.
     * The PMM will use this copy instead of Limine's
     * bootloader-reclaimable response structures.
     */
    for (uint64_t i = 0; i < memmap->entry_count; i++)
    {
        const struct limine_memmap_entry *source =
            memmap->entries[i];

        memory_regions[i].base = source->base;
        memory_regions[i].length = source->length;
        memory_regions[i].type = (boot_memory_type_t)source->type;
    }

    memory_region_count = (size_t)memmap->entry_count;

    /*
     * Preserve the HHDM and executable address information.
     */
    hhdm_offset = hhdm->offset;

    kernel_physical_base = executable->physical_base;
    kernel_virtual_base = executable->virtual_base;

    kernel_physical_end =
        executable->physical_base + kernel_image_size;

    return 1;
}

uint64_t boot_info_hhdm_offset(void)
{
    return hhdm_offset;
}

uint64_t boot_info_kernel_physical_base(void)
{
    return kernel_physical_base;
}

uint64_t boot_info_kernel_virtual_base(void)
{
    return kernel_virtual_base;
}

uint64_t boot_info_kernel_physical_end(void)
{
    return kernel_physical_end;
}

size_t boot_info_memory_region_count(void)
{
    return memory_region_count;
}

const boot_memory_region_t *boot_info_memory_regions(void)
{
    return memory_regions;
}
