#ifndef MAFIA_ELF64_H
#define MAFIA_ELF64_H

#include <stddef.h>
#include <stdint.h>
#include <vmm.h>

#define ELF64_MAX_LOAD_SEGMENTS 128U

typedef struct {
    uint64_t start;
    uint64_t end;
} elf64_segment_range_t;

typedef struct {
    uint64_t entry;
    uint64_t minimum_address;
    uint64_t maximum_address;
    uint16_t segment_count;
    elf64_segment_range_t segments[ELF64_MAX_LOAD_SEGMENTS];
} elf64_image_info_t;

/*
 * Loads a validated, static x86-64 ET_EXEC ELF image into an empty user
 * address space. Allocated data pages are owned by the caller after success.
 */
int elf64_load(vmm_address_space_t *space, const void *image,
               size_t image_size, elf64_image_info_t *result);

#endif
