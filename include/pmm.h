#ifndef MAFIA_PMM_H
#define MAFIA_PMM_H

#include <stdint.h>

#define PMM_PAGE_SIZE 4096ULL

/* Initialise once, after the boot adapter has published boot information. Returns 1 on success. */
int pmm_init(void);

/* Returns a physical page address, or 0 if no page is available. */
uint64_t pmm_alloc_page(void);

/* Frees a page previously returned by pmm_alloc_page(). */
/* Returns 1 on success; 0 for invalid, reserved, or already-free pages. */
int pmm_free_page(uint64_t physical_address);

/*
 * Returns the HHDM virtual address of a page currently allocated by PMM.
 * Returns NULL for unallocated, metadata, non-usable, or invalid addresses.
 * The caller must not use the pointer after freeing the page.
 */
void *pmm_phys_to_virt(uint64_t physical_address);

/* Total pages in BOOT_MEMORY_USABLE regions, including PMM bitmap metadata pages. */
uint64_t pmm_get_total_pages(void);

/* Pages currently available for allocation (excludes PMM bitmap metadata). */
uint64_t pmm_get_free_pages(void);

#endif
