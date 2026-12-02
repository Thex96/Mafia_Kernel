#include <stdint.h>
#include <stddef.h>

#include <boot_info.h>
#include <pmm.h>

#define PMM_MAX_REGIONS BOOT_INFO_MAX_MEMORY_REGIONS
#define PMM_BITMAP_BITS 64ULL

/* A failed initialisation is terminal: never expose a partially built PMM. */
typedef enum
{
    PMM_STATE_UNINITIALIZED = 0,
    PMM_STATE_INITIALIZING,
    PMM_STATE_READY,
    PMM_STATE_FAILED
} pmm_state_t;

typedef struct
{
    uint64_t physical_base;
    uint64_t page_count;
    uint64_t *bitmap;
    uint64_t bitmap_physical;
    uint64_t bitmap_words;
    uint64_t bitmap_pages;
    uint64_t free_pages;
} pmm_region_t;

static pmm_region_t regions[PMM_MAX_REGIONS];
static size_t region_count;
static uint64_t total_pages;
static uint64_t free_pages;
static pmm_state_t state = PMM_STATE_UNINITIALIZED;

static int align_up_u64(uint64_t value, uint64_t alignment, uint64_t *result)
{
    uint64_t remainder;
    uint64_t addition;

    if (result == NULL || alignment == 0)
        return 0;

    remainder = value % alignment;
    addition = remainder == 0 ? 0 : alignment - remainder;

    if (value > UINT64_MAX - addition)
        return 0;

    *result = value + addition;
    return 1;
}

static int physical_to_hhdm(uint64_t physical_address, void **result)
{
    uint64_t offset = boot_info_hhdm_offset();
    uint64_t virtual_address;

    if (result == NULL || physical_address > UINT64_MAX - offset)
        return 0;

    virtual_address = offset + physical_address;
    if (virtual_address == 0)
        return 0;

    *result = (void *)(uintptr_t)virtual_address;
    return 1;
}

static int bitmap_test(const pmm_region_t *region, uint64_t page_index)
{
    uint64_t word = page_index / PMM_BITMAP_BITS;
    uint64_t bit = page_index % PMM_BITMAP_BITS;
    return (region->bitmap[word] & (1ULL << bit)) != 0;
}

static void bitmap_set(pmm_region_t *region, uint64_t page_index)
{
    uint64_t word = page_index / PMM_BITMAP_BITS;
    uint64_t bit = page_index % PMM_BITMAP_BITS;
    region->bitmap[word] |= 1ULL << bit;
}

static void bitmap_clear(pmm_region_t *region, uint64_t page_index)
{
    uint64_t word = page_index / PMM_BITMAP_BITS;
    uint64_t bit = page_index % PMM_BITMAP_BITS;
    region->bitmap[word] &= ~(1ULL << bit);
}

int pmm_init(void)
{
    const boot_memory_region_t *memory_map;
    size_t memory_map_count;
    size_t planned_region_count = 0;
    uint64_t planned_total_pages = 0;
    uint64_t planned_free_pages = 0;

    if (state != PMM_STATE_UNINITIALIZED)
        return 0;

    state = PMM_STATE_INITIALIZING;

    memory_map = boot_info_memory_regions();
    memory_map_count = boot_info_memory_region_count();

    if (memory_map == NULL || memory_map_count == 0 ||
        memory_map_count > BOOT_INFO_MAX_MEMORY_REGIONS ||
        boot_info_hhdm_offset() == 0)
    {
        state = PMM_STATE_FAILED;
        return 0;
    }

    /*
     * Planning pass: validate every usable region and reserve bitmap storage
     * at the beginning of that same region. No physical memory is modified
     * until every region has passed this pass.
     */
    for (size_t i = 0; i < memory_map_count; i++)
    {
        const boot_memory_region_t *source = &memory_map[i];
        pmm_region_t *target;
        uint64_t pages;
        uint64_t words;
        uint64_t bitmap_bytes;
        uint64_t bitmap_bytes_rounded;
        uint64_t bitmap_page_count;
        void *bitmap_virtual;

        if (source->type != BOOT_MEMORY_USABLE)
            continue;

        if (planned_region_count >= PMM_MAX_REGIONS ||
            source->length == 0 ||
            (source->base % PMM_PAGE_SIZE) != 0 ||
            (source->length % PMM_PAGE_SIZE) != 0 ||
            source->length > UINT64_MAX - source->base)
        {
            state = PMM_STATE_FAILED;
            return 0;
        }

        pages = source->length / PMM_PAGE_SIZE;
        if (pages == 0 || pages > UINT64_MAX - (PMM_BITMAP_BITS - 1))
        {
            state = PMM_STATE_FAILED;
            return 0;
        }

        words = (pages + PMM_BITMAP_BITS - 1) / PMM_BITMAP_BITS;
        if (words > UINT64_MAX / sizeof(uint64_t))
        {
            state = PMM_STATE_FAILED;
            return 0;
        }

        bitmap_bytes = words * sizeof(uint64_t);
        if (!align_up_u64(bitmap_bytes, PMM_PAGE_SIZE, &bitmap_bytes_rounded))
        {
            state = PMM_STATE_FAILED;
            return 0;
        }

        bitmap_page_count = bitmap_bytes_rounded / PMM_PAGE_SIZE;
        if (bitmap_page_count == 0 || bitmap_page_count >= pages ||
            !physical_to_hhdm(source->base, &bitmap_virtual))
        {
            state = PMM_STATE_FAILED;
            return 0;
        }

        if (planned_total_pages > UINT64_MAX - pages)
        {
            state = PMM_STATE_FAILED;
            return 0;
        }

        target = &regions[planned_region_count++];
        target->physical_base = source->base;
        target->page_count = pages;
        target->bitmap = (uint64_t *)bitmap_virtual;
        target->bitmap_physical = source->base;
        target->bitmap_words = words;
        target->bitmap_pages = bitmap_page_count;
        target->free_pages = pages - bitmap_page_count;

        planned_total_pages += pages;
        planned_free_pages += pages - bitmap_page_count;
    }

    if (planned_region_count == 0 || planned_free_pages == 0)
    {
        state = PMM_STATE_FAILED;
        return 0;
    }

    /* Commit pass: all inputs and bitmap addresses have already been checked. */
    for (size_t i = 0; i < planned_region_count; i++)
    {
        pmm_region_t *region = &regions[i];

        for (uint64_t word = 0; word < region->bitmap_words; word++)
            region->bitmap[word] = UINT64_MAX;

        /* Pages occupied by the bitmap itself are permanently reserved. */
        for (uint64_t page = region->bitmap_pages;
             page < region->page_count;
             page++)
        {
            bitmap_clear(region, page);
        }

        /* Bits beyond the end of the region must remain marked unavailable. */
        if ((region->page_count % PMM_BITMAP_BITS) != 0)
        {
            uint64_t valid_bits = region->page_count % PMM_BITMAP_BITS;
            uint64_t last_word = region->bitmap_words - 1;
            region->bitmap[last_word] |= (~0ULL << valid_bits);
        }
    }

    region_count = planned_region_count;
    total_pages = planned_total_pages;
    free_pages = planned_free_pages;
    state = PMM_STATE_READY;
    return 1;
}

uint64_t pmm_alloc_page(void)
{
    if (state != PMM_STATE_READY)
        return 0;

    for (size_t i = 0; i < region_count; i++)
    {
        pmm_region_t *region = &regions[i];

        if (region->free_pages == 0)
            continue;

        for (uint64_t word = 0; word < region->bitmap_words; word++)
        {
            uint64_t available = ~region->bitmap[word];

            if (available == 0)
                continue;

            unsigned int bit = (unsigned int)__builtin_ctzll(available);
            uint64_t page_index = word * PMM_BITMAP_BITS + bit;

            if (page_index >= region->page_count)
                continue;

            bitmap_set(region, page_index);
            region->free_pages--;
            free_pages--;
            return region->physical_base + page_index * PMM_PAGE_SIZE;
        }
    }

    return 0;
}

int pmm_free_page(uint64_t physical_address)
{
    if (state != PMM_STATE_READY || physical_address == 0 ||
        (physical_address % PMM_PAGE_SIZE) != 0)
        return 0;

    for (size_t i = 0; i < region_count; i++)
    {
        pmm_region_t *region = &regions[i];
        uint64_t region_bytes = region->page_count * PMM_PAGE_SIZE;
        uint64_t region_end = region->physical_base + region_bytes;
        uint64_t page_index;

        if (physical_address < region->physical_base ||
            physical_address >= region_end)
            continue;

        page_index = (physical_address - region->physical_base) / PMM_PAGE_SIZE;

        if (page_index < region->bitmap_pages ||
            !bitmap_test(region, page_index))
            return 0;

        bitmap_clear(region, page_index);
        region->free_pages++;
        free_pages++;
        return 1;
    }

    return 0;
}

void *pmm_phys_to_virt(uint64_t physical_address)
{
    if (state != PMM_STATE_READY || physical_address == 0 ||
        (physical_address % PMM_PAGE_SIZE) != 0)
        return NULL;

    for (size_t i = 0; i < region_count; i++)
    {
        pmm_region_t *region = &regions[i];
        uint64_t region_end = region->physical_base +
                              region->page_count * PMM_PAGE_SIZE;
        uint64_t page_index;
        void *virtual_address;

        if (physical_address < region->physical_base ||
            physical_address >= region_end)
            continue;

        page_index = (physical_address - region->physical_base) / PMM_PAGE_SIZE;

        if (page_index < region->bitmap_pages ||
            !bitmap_test(region, page_index) ||
            !physical_to_hhdm(physical_address, &virtual_address))
            return NULL;

        return virtual_address;
    }

    return NULL;
}

uint64_t pmm_get_free_pages(void)
{
    return state == PMM_STATE_READY ? free_pages : 0;
}

uint64_t pmm_get_total_pages(void)
{
    return state == PMM_STATE_READY ? total_pages : 0;
}
