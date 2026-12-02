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
#define ENTRY_GLOBAL       (1ULL << 8)
#define ENTRY_NX           (1ULL << 63)
#define TABLE_ENTRIES      512U
#define USER_PML4_ENTRIES  256U

static uint64_t kernel_root_physical;
static uint64_t active_root_physical;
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
    low = (uint32_t)efer;
    high = (uint32_t)(efer >> 32);
    __asm__ volatile ("wrmsr" : : "a"(low), "d"(high), "c"(0xC0000080U) : "memory");
}

static int canonical_address(uint64_t address)
{
    uint64_t upper = address >> 48;
    return ((address & (1ULL << 47)) == 0) ? upper == 0 : upper == 0xffff;
}

static int is_user_address(uint64_t address)
{
    return canonical_address(address) && (address & (1ULL << 47)) == 0;
}

static void invalidate_page(uint64_t address)
{
    __asm__ volatile ("invlpg (%0)" : : "r"((void *)(uintptr_t)address) : "memory");
}

static uint64_t *table_pointer(uint64_t physical)
{
    uint64_t offset = boot_info_hhdm_offset();
    if ((physical & (VMM_PAGE_SIZE - 1)) != 0 ||
        physical > UINT64_MAX - offset)
        return NULL;
    return (uint64_t *)(uintptr_t)(offset + physical);
}

static uint64_t allocate_table(void)
{
    uint64_t physical = pmm_alloc_page();
    uint64_t *table;
    if (physical == 0) return 0;
    table = table_pointer(physical);
    if (table == NULL) {
        (void)pmm_free_page(physical);
        return 0;
    }
    for (size_t i = 0; i < TABLE_ENTRIES; ++i) table[i] = 0;
    return physical;
}

static int valid_space(const vmm_address_space_t *space)
{
    return initialized && space != NULL && space->root_physical != 0 &&
           (space->root_physical & (VMM_PAGE_SIZE - 1)) == 0 &&
           table_pointer(space->root_physical) != NULL;
}

static int validate_mapping(uint64_t virtual_address,
                            uint64_t physical_address, uint64_t flags)
{
    if (!canonical_address(virtual_address) ||
        (virtual_address & (VMM_PAGE_SIZE - 1)) != 0 ||
        (physical_address & (VMM_PAGE_SIZE - 1)) != 0 ||
        (physical_address & ~ENTRY_ADDRESS_MASK) != 0 ||
        (flags & VMM_FLAG_PRESENT) == 0 ||
        ((flags & VMM_FLAG_NO_EXECUTE) != 0 && !nx_supported))
        return 0;
    return 1;
}

/* Promote the permission bits required by x86-64 at every paging level. */
static int promote_parent_permissions(uint64_t root, uint64_t virtual_address,
                                      uint64_t parent_flags)
{
    uint64_t indices[3] = {
        (virtual_address >> 39) & 0x1ff,
        (virtual_address >> 30) & 0x1ff,
        (virtual_address >> 21) & 0x1ff
    };
    uint64_t *table = table_pointer(root);

    if (table == NULL) return 0;

    for (size_t level = 0; level < 3; ++level) {
        uint64_t entry = table[indices[level]];
        if ((entry & ENTRY_PRESENT) == 0 || (entry & ENTRY_HUGE) != 0)
            return 0;
        table[indices[level]] = entry | parent_flags;
        table = table_pointer(entry & ENTRY_ADDRESS_MASK);
        if (table == NULL) return 0;
    }
    return 1;
}

/* Walks to a PTE. Intermediate tables are allocated only when create != 0. */
static uint64_t *walk_leaf(uint64_t root, uint64_t virtual_address,
                           int create, uint64_t flags)
{
    uint64_t indices[4] = {
        (virtual_address >> 39) & 0x1ff,
        (virtual_address >> 30) & 0x1ff,
        (virtual_address >> 21) & 0x1ff,
        (virtual_address >> 12) & 0x1ff
    };
    uint64_t *table = table_pointer(root);
    if (table == NULL) return NULL;

    for (size_t level = 0; level < 3; ++level) {
        uint64_t entry = table[indices[level]];
        if ((entry & ENTRY_PRESENT) == 0) {
            uint64_t child;
            if (!create) return NULL;
            child = allocate_table();
            if (child == 0) return NULL;
            entry = child | ENTRY_PRESENT | ENTRY_WRITABLE;
            if ((flags & VMM_FLAG_USER) != 0) entry |= ENTRY_USER;
            table[indices[level]] = entry;
        } else {
            if ((entry & ENTRY_HUGE) != 0) return NULL;
            if (create) {
                if ((flags & VMM_FLAG_WRITABLE) != 0)
                    table[indices[level]] |= ENTRY_WRITABLE;
                if ((flags & VMM_FLAG_USER) != 0)
                    table[indices[level]] |= ENTRY_USER;
                entry = table[indices[level]];
            }
        }
        table = table_pointer(entry & ENTRY_ADDRESS_MASK);
        if (table == NULL) return NULL;
    }
    return &table[indices[3]];
}

static uint64_t encode_leaf_flags(uint64_t flags)
{
    uint64_t result = ENTRY_PRESENT;
    if ((flags & VMM_FLAG_WRITABLE) != 0) result |= ENTRY_WRITABLE;
    if ((flags & VMM_FLAG_USER) != 0) result |= ENTRY_USER;
    if ((flags & VMM_FLAG_WRITE_THROUGH) != 0) result |= (1ULL << 3);
    if ((flags & VMM_FLAG_CACHE_DISABLE) != 0) result |= (1ULL << 4);
    if ((flags & VMM_FLAG_GLOBAL) != 0) result |= ENTRY_GLOBAL;
    if ((flags & VMM_FLAG_NO_EXECUTE) != 0) result |= ENTRY_NX;
    return result;
}

int vmm_init(void)
{
    uint64_t cr3, cr4;
    if (initialized || pmm_get_free_pages() == 0 ||
        !boot_info_is_initialized() || boot_info_hhdm_offset() == 0)
        return 0;

    __asm__ volatile ("mov %%cr4, %0" : "=r"(cr4));
    if ((cr4 & (1ULL << 12)) != 0) return 0; /* LA57 is not supported. */

    nx_supported = cpu_has_nx();
    if (nx_supported) enable_nx();

    __asm__ volatile ("mov %%cr3, %0" : "=r"(cr3));
    kernel_root_physical = cr3 & ENTRY_ADDRESS_MASK;
    if (kernel_root_physical == 0 ||
        table_pointer(kernel_root_physical) == NULL)
        return 0;

    active_root_physical = kernel_root_physical;
    initialized = 1;
    return 1;
}

int vmm_map_page_in(const vmm_address_space_t *space,
                    uint64_t virtual_address, uint64_t physical_address,
                    uint64_t flags)
{
    uint64_t *leaf;
    if (!valid_space(space) ||
        !validate_mapping(virtual_address, physical_address, flags))
        return 0;

    /* User mappings must remain in the lower canonical half. */
    if ((flags & VMM_FLAG_USER) != 0 && !is_user_address(virtual_address))
        return 0;

    /* A process address space may not modify shared kernel-half mappings. */
    if (space->root_physical != kernel_root_physical &&
        !is_user_address(virtual_address))
        return 0;

    leaf = walk_leaf(space->root_physical, virtual_address, 1, flags);
    if (leaf == NULL || (*leaf & ENTRY_PRESENT) != 0) return 0;

    *leaf = (physical_address & ENTRY_ADDRESS_MASK) | encode_leaf_flags(flags);
    if (space->root_physical == active_root_physical)
        invalidate_page(virtual_address);
    return 1;
}

int vmm_unmap_page_in(const vmm_address_space_t *space, uint64_t virtual_address)
{
    uint64_t *leaf;
    if (!valid_space(space) || !canonical_address(virtual_address) ||
        (virtual_address & (VMM_PAGE_SIZE - 1)) != 0)
        return 0;
    if (space->root_physical != kernel_root_physical &&
        !is_user_address(virtual_address))
        return 0;

    leaf = walk_leaf(space->root_physical, virtual_address, 0, 0);
    if (leaf == NULL || (*leaf & ENTRY_PRESENT) == 0) return 0;
    *leaf = 0;
    if (space->root_physical == active_root_physical)
        invalidate_page(virtual_address);
    return 1;
}

int vmm_translate_in(const vmm_address_space_t *space,
                     uint64_t virtual_address, uint64_t *physical_address)
{
    uint64_t indices[4];
    uint64_t *table;
    if (!valid_space(space) || physical_address == NULL ||
        !canonical_address(virtual_address))
        return 0;

    indices[0] = (virtual_address >> 39) & 0x1ff;
    indices[1] = (virtual_address >> 30) & 0x1ff;
    indices[2] = (virtual_address >> 21) & 0x1ff;
    indices[3] = (virtual_address >> 12) & 0x1ff;
    table = table_pointer(space->root_physical);
    if (table == NULL) return 0;

    for (size_t level = 0; level < 4; ++level) {
        uint64_t entry = table[indices[level]];
        if ((entry & ENTRY_PRESENT) == 0) return 0;
        if (level == 1 && (entry & ENTRY_HUGE) != 0) {
            *physical_address = (entry & 0x000fffffc0000000ULL) +
                                (virtual_address & 0x3fffffffULL);
            return 1;
        }
        if (level == 2 && (entry & ENTRY_HUGE) != 0) {
            *physical_address = (entry & 0x000fffffffe00000ULL) +
                                (virtual_address & 0x1fffffULL);
            return 1;
        }
        if (level == 3) {
            *physical_address = (entry & ENTRY_ADDRESS_MASK) +
                                (virtual_address & 0xfffULL);
            return 1;
        }
        table = table_pointer(entry & ENTRY_ADDRESS_MASK);
        if (table == NULL) return 0;
    }
    return 0;
}

int vmm_user_range_accessible(uint64_t address, uint64_t length, int write_access)
{
    uint64_t end;
    uint64_t cursor;
    if (!initialized || length == 0 || address >= (1ULL << 47) ||
        length - 1ULL > UINT64_MAX - address)
        return 0;
    end = address + length - 1ULL;
    if (end >= (1ULL << 47))
        return 0;

    cursor = address & ~(VMM_PAGE_SIZE - 1ULL);
    for (;;) {
        uint64_t indices[4] = {
            (cursor >> 39) & 0x1ff,
            (cursor >> 30) & 0x1ff,
            (cursor >> 21) & 0x1ff,
            (cursor >> 12) & 0x1ff
        };
        uint64_t *table = table_pointer(active_root_physical);
        if (table == NULL)
            return 0;
        for (size_t level = 0; level < 4; ++level) {
            uint64_t entry = table[indices[level]];
            if ((entry & (ENTRY_PRESENT | ENTRY_USER)) !=
                (ENTRY_PRESENT | ENTRY_USER))
                return 0;
            if (write_access && (entry & ENTRY_WRITABLE) == 0)
                return 0;
            if (level == 3 || ((level == 1 || level == 2) &&
                               (entry & ENTRY_HUGE) != 0))
                break;
            table = table_pointer(entry & ENTRY_ADDRESS_MASK);
            if (table == NULL)
                return 0;
        }
        if (cursor >= (end & ~(VMM_PAGE_SIZE - 1ULL)))
            break;
        if (cursor > UINT64_MAX - VMM_PAGE_SIZE)
            return 0;
        cursor += VMM_PAGE_SIZE;
    }
    return 1;
}

int vmm_protect_page_in(const vmm_address_space_t *space,
                        uint64_t virtual_address, uint64_t flags)
{
    uint64_t *leaf;
    if (!valid_space(space) || !canonical_address(virtual_address) ||
        (virtual_address & (VMM_PAGE_SIZE - 1)) != 0 ||
        (flags & VMM_FLAG_PRESENT) == 0 ||
        ((flags & VMM_FLAG_NO_EXECUTE) != 0 && !nx_supported))
        return 0;
    if ((flags & VMM_FLAG_USER) != 0 && !is_user_address(virtual_address))
        return 0;
    if (space->root_physical != kernel_root_physical &&
        !is_user_address(virtual_address))
        return 0;

    leaf = walk_leaf(space->root_physical, virtual_address, 0, 0);
    if (leaf == NULL || (*leaf & ENTRY_PRESENT) == 0) return 0;

    /* x86-64 requires USER/WRITABLE permission at every paging level. */
    {
        uint64_t parent_flags = 0;
        if ((flags & VMM_FLAG_USER) != 0) parent_flags |= ENTRY_USER;
        if ((flags & VMM_FLAG_WRITABLE) != 0) parent_flags |= ENTRY_WRITABLE;
        if (parent_flags != 0 &&
            !promote_parent_permissions(space->root_physical, virtual_address,
                                         parent_flags))
            return 0;
    }

    *leaf = (*leaf & ENTRY_ADDRESS_MASK) | encode_leaf_flags(flags);
    if (space->root_physical == active_root_physical)
        invalidate_page(virtual_address);
    return 1;
}

int vmm_address_space_create(vmm_address_space_t *space)
{
    uint64_t new_root_physical;
    uint64_t *new_root, *kernel_root;

    if (!initialized || space == NULL || space->root_physical != 0)
        return 0;

    new_root_physical = allocate_table();
    if (new_root_physical == 0) return 0;
    new_root = table_pointer(new_root_physical);
    kernel_root = table_pointer(kernel_root_physical);
    if (new_root == NULL || kernel_root == NULL) {
        (void)pmm_free_page(new_root_physical);
        return 0;
    }

    /* Copy only the upper canonical half; lower user mappings start empty. */
    for (size_t i = USER_PML4_ENTRIES; i < TABLE_ENTRIES; ++i)
        new_root[i] = kernel_root[i];

    space->root_physical = new_root_physical;
    return 1;
}

int vmm_address_space_switch(const vmm_address_space_t *space)
{
    uint64_t saved_flags;
    if (!valid_space(space)) return 0;

    __asm__ volatile ("pushfq; popq %0; cli"
                      : "=r"(saved_flags) : : "memory");
    active_root_physical = space->root_physical;
    __asm__ volatile ("mov %0, %%cr3" : : "r"(active_root_physical) : "memory");
    if ((saved_flags & (1ULL << 9)) != 0)
        __asm__ volatile ("sti" : : : "memory");
    return 1;
}

/* Frees page-table pages only. Leaf data pages remain owned by the caller. */
static int destroy_table_tree(uint64_t table_physical, unsigned int level)
{
    uint64_t *table = table_pointer(table_physical);
    if (table == NULL || level == 0) return 0;

    if (level > 1) {
        for (size_t i = 0; i < TABLE_ENTRIES; ++i) {
            uint64_t entry = table[i];
            if ((entry & ENTRY_PRESENT) == 0) continue;
            if ((entry & ENTRY_HUGE) != 0) continue;
            if (!destroy_table_tree(entry & ENTRY_ADDRESS_MASK, level - 1))
                return 0;
            table[i] = 0;
        }
    }

    return pmm_free_page(table_physical);
}

int vmm_address_space_destroy(vmm_address_space_t *space)
{
    uint64_t *root;
    uint64_t physical;

    if (!valid_space(space) ||
        space->root_physical == kernel_root_physical ||
        space->root_physical == active_root_physical)
        return 0;

    physical = space->root_physical;
    root = table_pointer(physical);
    if (root == NULL) return 0;

    for (size_t i = 0; i < USER_PML4_ENTRIES; ++i) {
        uint64_t entry = root[i];
        if ((entry & ENTRY_PRESENT) == 0) continue;
        if (!destroy_table_tree(entry & ENTRY_ADDRESS_MASK, 3))
            return 0;
        root[i] = 0;
    }

    if (!pmm_free_page(physical)) return 0;
    space->root_physical = 0;
    return 1;
}

int vmm_map_page(uint64_t virtual_address, uint64_t physical_address, uint64_t flags)
{
    vmm_address_space_t active = { .root_physical = active_root_physical };
    return vmm_map_page_in(&active, virtual_address, physical_address, flags);
}

int vmm_unmap_page(uint64_t virtual_address)
{
    vmm_address_space_t active = { .root_physical = active_root_physical };
    return vmm_unmap_page_in(&active, virtual_address);
}

int vmm_translate(uint64_t virtual_address, uint64_t *physical_address)
{
    vmm_address_space_t active = { .root_physical = active_root_physical };
    return vmm_translate_in(&active, virtual_address, physical_address);
}

uint64_t vmm_get_root_physical(void)
{
    return initialized ? active_root_physical : 0;
}

uint64_t vmm_get_kernel_root_physical(void)
{
    return initialized ? kernel_root_physical : 0;
}

int vmm_nx_supported(void)
{
    return initialized ? nx_supported : 0;
}
