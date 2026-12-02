#ifndef MAFIA_KHEAP_H
#define MAFIA_KHEAP_H

#include <stddef.h>
#include <stdint.h>

int kheap_init(void);
void *kheap_alloc(size_t size);
void kheap_free(void *pointer);
size_t kheap_get_mapped_bytes(void);
size_t kheap_get_free_bytes(void);

#endif
