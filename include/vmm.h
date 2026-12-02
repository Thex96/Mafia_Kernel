#ifndef MAFIA_VMM_H
#define MAFIA_VMM_H

#include <stdint.h>

#define VMM_PAGE_SIZE 4096ULL
#define VMM_FLAG_PRESENT       (1ULL << 0)
#define VMM_FLAG_WRITABLE      (1ULL << 1)
#define VMM_FLAG_USER          (1ULL << 2)
#define VMM_FLAG_WRITE_THROUGH (1ULL << 3)
#define VMM_FLAG_CACHE_DISABLE (1ULL << 4)
#define VMM_FLAG_GLOBAL        (1ULL << 8)
#define VMM_FLAG_NO_EXECUTE    (1ULL << 63)

/* An address space owns its root and page-table pages, not mapped data pages. */
typedef struct {
    uint64_t root_physical;
} vmm_address_space_t;

/* Initializes against the four-level page tables supplied by the bootloader. */
int vmm_init(void);

/* Legacy operations target the currently active address space. */
int vmm_map_page(uint64_t virtual_address, uint64_t physical_address, uint64_t flags);
int vmm_unmap_page(uint64_t virtual_address);
int vmm_translate(uint64_t virtual_address, uint64_t *physical_address);
/* Validates every page in a current-address-space user buffer. */
int vmm_user_range_accessible(uint64_t address, uint64_t length, int write_access);

/* Independent user address spaces share the kernel's upper-half mappings. */
int vmm_address_space_create(vmm_address_space_t *space);
int vmm_address_space_switch(const vmm_address_space_t *space);
int vmm_address_space_destroy(vmm_address_space_t *space);
int vmm_map_page_in(const vmm_address_space_t *space,
                    uint64_t virtual_address, uint64_t physical_address,
                    uint64_t flags);
int vmm_unmap_page_in(const vmm_address_space_t *space, uint64_t virtual_address);
int vmm_translate_in(const vmm_address_space_t *space,
                     uint64_t virtual_address, uint64_t *physical_address);
int vmm_protect_page_in(const vmm_address_space_t *space,
                        uint64_t virtual_address, uint64_t flags);

uint64_t vmm_get_root_physical(void);
uint64_t vmm_get_kernel_root_physical(void);
int vmm_nx_supported(void);

#endif
