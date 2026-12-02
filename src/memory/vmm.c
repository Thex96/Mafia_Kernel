#include <stdint.h>
#include <stddef.h>
#include <vmm.h>
#include <pmm.h>
#include <boot_info.h>

#define ENTRY_ADDRESS_MASK 0x000ffffffffff000ULL
#define ENTRY_PRESENT      (1ULL << 0)
#define ENTRY_WRITABLE     (1ULL << 1)
#define ENTRY_USER         (1ULL << 2)
#define ENTRY_HUGE         (1ULL << 7)
#define ENTRY_NX           (1ULL << 63)
#define TABLE_ENTRIES      512U

static uint64_t root_physical;
static int initialized;
static int nx_supported;

static int cpu_has_nx(void)
{
    uint32_t eax = 0x80000000U, ebx, ecx, edx;
    __asm__ volatile ("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    if (eax < 0x80000001U) return 0;
    eax = 0x80000001U;
    __asm__ volatile ("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    return (edx & (1U << 20)) != 0;
}

static void enable_nx(void)
{
    uint32_t low, high;
    uint64_t efer;
    __asm__ volatile ("rdmsr" : "=a"(low), "=d"(high) : "c"(0xC0000080U));
    efer = ((uint64_t)high << 32) | low;
    efer |= (1ULL << 11);
    low = (uint32_t)efer; high = (uint32_t)(efer >> 32);
    __asm__ volatile ("wrmsr" : : "a"(low), "d"(high), "c"(0xC0000080U) : "memory");
}

static int canonical_address(uint64_t address)
{
    uint64_t upper = address >> 48;
    return ((address & (1ULL << 47)) == 0) ? upper == 0 : upper == 0xffff;
}

static void invalidate_page(uint64_t address)
{
    __asm__ volatile ("invlpg (%0)" : : "r"((void *)(uintptr_t)address) : "memory");
}

static uint64_t *table_pointer(uint64_t physical)
{
    uint64_t offset = boot_info_hhdm_offset();
    if (physical > UINT64_MAX - offset)
        return NULL;
    return (uint64_t *)(uintptr_t)(offset + physical);
}

static uint64_t allocate_table(void)
{
    uint64_t physical = pmm_alloc_page();
    uint64_t *table;
    if (physical == 0)
        return 0;
    table = table_pointer(physical);
    if (table == NULL)
    {
        (void)pmm_free_page(physical);
        return 0;
    }
    for (size_t i = 0; i < TABLE_ENTRIES; i++)
        table[i] = 0;
    return physical;
}

int vmm_init(void)
{
    uint64_t cr3;
    uint64_t cr4;
    if (initialized || pmm_get_free_pages() == 0 || boot_info_hhdm_offset() == 0)
        return 0;
    /* This implementation deliberately supports four-level paging only. */
    __asm__ volatile ("mov %%cr4, %0" : "=r"(cr4));
    if ((cr4 & (1ULL << 12)) != 0) /* CR4.LA57 */
        return 0;
    nx_supported = cpu_has_nx();
    if (nx_supported) enable_nx();
    __asm__ volatile ("mov %%cr3, %0" : "=r"(cr3));
    root_physical = cr3 & ENTRY_ADDRESS_MASK;
    if (root_physical == 0 || table_pointer(root_physical) == NULL)
        return 0;
    initialized = 1;
    return 1;
}

int vmm_map_page(uint64_t virtual_address, uint64_t physical_address, uint64_t flags)
{
    uint64_t indices[4];
    uint64_t *table;
    uint64_t entry_flags;
    if (!initialized || !canonical_address(virtual_address) ||
        (virtual_address & (VMM_PAGE_SIZE - 1)) != 0 ||
        (physical_address & (VMM_PAGE_SIZE - 1)) != 0 ||
        (physical_address & ~ENTRY_ADDRESS_MASK) != 0 ||
        (flags & VMM_FLAG_PRESENT) == 0 ||
        ((flags & VMM_FLAG_NO_EXECUTE) != 0 && !nx_supported))
        return 0;

    indices[0] = (virtual_address >> 39) & 0x1ff;
    indices[1] = (virtual_address >> 30) & 0x1ff;
    indices[2] = (virtual_address >> 21) & 0x1ff;
    indices[3] = (virtual_address >> 12) & 0x1ff;
    table = table_pointer(root_physical);
    if (table == NULL)
        return 0;

    for (size_t level = 0; level < 3; level++)
    {
        uint64_t entry = table[indices[level]];
        if ((entry & ENTRY_PRESENT) == 0)
        {
            uint64_t child = allocate_table();
            if (child == 0)
                return 0;
            table[indices[level]] = child | ENTRY_PRESENT | ENTRY_WRITABLE |
                ((flags & VMM_FLAG_USER) ? ENTRY_USER : 0);
            entry = table[indices[level]];
        }
        else
        {
            if ((entry & ENTRY_HUGE) != 0)
                return 0;
            if ((flags & VMM_FLAG_WRITABLE) != 0)
                table[indices[level]] |= ENTRY_WRITABLE;
            if ((flags & VMM_FLAG_USER) != 0)
                table[indices[level]] |= ENTRY_USER;
        }
        table = table_pointer(entry & ENTRY_ADDRESS_MASK);
        if (table == NULL)
            return 0;
    }

    if ((table[indices[3]] & ENTRY_PRESENT) != 0)
        return 0;

    entry_flags = ENTRY_PRESENT;
    if ((flags & VMM_FLAG_WRITABLE) != 0) entry_flags |= ENTRY_WRITABLE;
    if ((flags & VMM_FLAG_USER) != 0) entry_flags |= ENTRY_USER;
    if ((flags & VMM_FLAG_WRITE_THROUGH) != 0) entry_flags |= (1ULL << 3);
    if ((flags & VMM_FLAG_CACHE_DISABLE) != 0) entry_flags |= (1ULL << 4);
    if ((flags & VMM_FLAG_GLOBAL) != 0) entry_flags |= (1ULL << 8);
    if ((flags & VMM_FLAG_NO_EXECUTE) != 0) entry_flags |= ENTRY_NX;

    table[indices[3]] = (physical_address & ENTRY_ADDRESS_MASK) | entry_flags;
    invalidate_page(virtual_address);
    return 1;
}

int vmm_unmap_page(uint64_t virtual_address)
{
    uint64_t indices[4];
    uint64_t *table;
    if (!initialized || !canonical_address(virtual_address) ||
        (virtual_address & (VMM_PAGE_SIZE - 1)) != 0)
        return 0;
    indices[0] = (virtual_address >> 39) & 0x1ff;
    indices[1] = (virtual_address >> 30) & 0x1ff;
    indices[2] = (virtual_address >> 21) & 0x1ff;
    indices[3] = (virtual_address >> 12) & 0x1ff;
    table = table_pointer(root_physical);
    if (table == NULL) return 0;
    for (size_t level = 0; level < 3; level++)
    {
        uint64_t entry = table[indices[level]];
        if ((entry & ENTRY_PRESENT) == 0 || (entry & ENTRY_HUGE) != 0) return 0;
        table = table_pointer(entry & ENTRY_ADDRESS_MASK);
        if (table == NULL) return 0;
    }
    if ((table[indices[3]] & ENTRY_PRESENT) == 0) return 0;
    table[indices[3]] = 0;
    invalidate_page(virtual_address);
    return 1;
}

int vmm_translate(uint64_t virtual_address, uint64_t *physical_address)
{
    uint64_t indices[4];
    uint64_t *table;
    if (!initialized || physical_address == NULL || !canonical_address(virtual_address))
        return 0;
    indices[0] = (virtual_address >> 39) & 0x1ff;
    indices[1] = (virtual_address >> 30) & 0x1ff;
    indices[2] = (virtual_address >> 21) & 0x1ff;
    indices[3] = (virtual_address >> 12) & 0x1ff;
    table = table_pointer(root_physical);
    if (table == NULL) return 0;
    for (size_t level = 0; level < 4; level++)
    {
        uint64_t entry = table[indices[level]];
        if ((entry & ENTRY_PRESENT) == 0) return 0;
        if (level == 1 && (entry & ENTRY_HUGE) != 0)
        {
            *physical_address = (entry & 0x000fffffc0000000ULL) +
                                (virtual_address & 0x3fffffffULL);
            return 1;
        }
        if (level == 2 && (entry & ENTRY_HUGE) != 0)
        {
            *physical_address = (entry & 0x000fffffffe00000ULL) +
                                (virtual_address & 0x1fffffULL);
            return 1;
        }
        if (level == 3)
        {
            *physical_address = (entry & ENTRY_ADDRESS_MASK) +
                                (virtual_address & 0xfffULL);
            return 1;
        }
        table = table_pointer(entry & ENTRY_ADDRESS_MASK);
        if (table == NULL) return 0;
    }
    return 0;
}

uint64_t vmm_get_root_physical(void)
{
    return initialized ? root_physical : 0;
}
