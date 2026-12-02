#ifndef MAFIA_VMM_H
#define MAFIA_VMM_H

#include <stdint.h>

#define VMM_PAGE_SIZE 4096ULL
#define VMM_FLAG_PRESENT  (1ULL << 0)
#define VMM_FLAG_WRITABLE (1ULL << 1)
#define VMM_FLAG_USER     (1ULL << 2)
#define VMM_FLAG_WRITE_THROUGH (1ULL << 3)
#define VMM_FLAG_CACHE_DISABLE (1ULL << 4)
#define VMM_FLAG_GLOBAL   (1ULL << 8)
#define VMM_FLAG_NO_EXECUTE (1ULL << 63)

/* Operates on the active Limine-created four-level page tables. */
int vmm_init(void);
int vmm_map_page(uint64_t virtual_address, uint64_t physical_address, uint64_t flags);
int vmm_unmap_page(uint64_t virtual_address);
int vmm_translate(uint64_t virtual_address, uint64_t *physical_address);
uint64_t vmm_get_root_physical(void);

#endif
