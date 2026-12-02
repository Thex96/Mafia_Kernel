#include <stddef.h>
#include <stdint.h>
#include <kheap.h>
#include <pmm.h>
#include <vmm.h>

#define KHEAP_BASE       0xffffc00000000000ULL
#define KHEAP_MAX_BYTES  (64ULL * 1024ULL * 1024ULL)
#define KHEAP_ALIGNMENT  16ULL
#define KHEAP_PAGE_SIZE  4096ULL

#define BLOCK_MAGIC 0x4D41464941424C4FULL

typedef struct heap_block
{
    uint64_t magic;
    size_t size;
    int free;
    struct heap_block *previous;
    struct heap_block *next;
} heap_block_t;

#define HEADER_SIZE ((sizeof(heap_block_t) + (KHEAP_ALIGNMENT - 1)) & ~(KHEAP_ALIGNMENT - 1))

static heap_block_t *first_block;
static size_t mapped_bytes;
static int initialized;

static int align_size(size_t value, size_t *result)
{
    if (result == NULL || value > SIZE_MAX - (KHEAP_ALIGNMENT - 1))
        return 0;
    *result = (value + (KHEAP_ALIGNMENT - 1)) & ~(KHEAP_ALIGNMENT - 1);
    return 1;
}

static int grow_heap(size_t minimum)
{
    size_t required;
    size_t pages;
    size_t bytes;
    uint64_t virtual_base;
    heap_block_t *block;
    if (minimum > KHEAP_MAX_BYTES - mapped_bytes) return 0;
    if (!align_size(minimum, &required)) return 0;
    if (required < KHEAP_PAGE_SIZE) required = KHEAP_PAGE_SIZE;
    if (required > KHEAP_MAX_BYTES - mapped_bytes) return 0;
    pages = (required + KHEAP_PAGE_SIZE - 1) / KHEAP_PAGE_SIZE;
    if (pages > (KHEAP_MAX_BYTES - mapped_bytes) / KHEAP_PAGE_SIZE)
        return 0;
    bytes = pages * KHEAP_PAGE_SIZE;
    virtual_base = KHEAP_BASE + mapped_bytes;

    for (size_t i = 0; i < pages; i++)
    {
        uint64_t physical = pmm_alloc_page();
        if (physical == 0)
        {
            /* Roll back every page mapped during this growth attempt. */
            for (size_t j = 0; j < i; j++)
            {
                uint64_t old_physical;
                uint64_t address = virtual_base + j * KHEAP_PAGE_SIZE;
                if (vmm_translate(address, &old_physical))
                {
                    (void)vmm_unmap_page(address);
                    (void)pmm_free_page(old_physical & ~(KHEAP_PAGE_SIZE - 1));
                }
            }
            return 0;
        }
        if (!vmm_map_page(virtual_base + i * KHEAP_PAGE_SIZE, physical,
                          VMM_FLAG_PRESENT | VMM_FLAG_WRITABLE | VMM_FLAG_NO_EXECUTE))
        {
            (void)pmm_free_page(physical);
            for (size_t j = 0; j < i; j++)
            {
                uint64_t old_physical;
                uint64_t address = virtual_base + j * KHEAP_PAGE_SIZE;
                if (vmm_translate(address, &old_physical))
                {
                    (void)vmm_unmap_page(address);
                    (void)pmm_free_page(old_physical & ~(KHEAP_PAGE_SIZE - 1));
                }
            }
            return 0;
        }
    }

    block = (heap_block_t *)(uintptr_t)virtual_base;
    block->magic = BLOCK_MAGIC;
    block->size = bytes;
    block->free = 1;
    block->previous = NULL;
    block->next = NULL;

    if (first_block == NULL)
        first_block = block;
    else
    {
        heap_block_t *tail = first_block;
        while (tail->next != NULL) tail = tail->next;
        tail->next = block;
        block->previous = tail;
    }
    mapped_bytes += bytes;
    return 1;
}

int kheap_init(void)
{
    if (initialized) return 0;
    if (!grow_heap(KHEAP_PAGE_SIZE)) return 0;
    initialized = 1;
    return 1;
}

void *kheap_alloc(size_t size)
{
    size_t aligned;
    heap_block_t *block;
    if (!initialized || size == 0 || !align_size(size, &aligned)) return NULL;
    for (;;)
    {
        for (block = first_block; block != NULL; block = block->next)
        {
            if (block->magic != BLOCK_MAGIC) return NULL;
            if (!block->free || block->size < HEADER_SIZE + aligned) continue;
            if (block->size >= HEADER_SIZE + aligned + HEADER_SIZE + KHEAP_ALIGNMENT)
            {
                heap_block_t *split = (heap_block_t *)((uintptr_t)block + HEADER_SIZE + aligned);
                split->magic = BLOCK_MAGIC;
                split->size = block->size - HEADER_SIZE - aligned;
                split->free = 1;
                split->previous = block;
                split->next = block->next;
                if (split->next != NULL) split->next->previous = split;
                block->next = split;
                block->size = HEADER_SIZE + aligned;
            }
            block->free = 0;
            return (void *)((uintptr_t)block + HEADER_SIZE);
        }
        if (!grow_heap(aligned + HEADER_SIZE)) return NULL;
    }
}

void kheap_free(void *pointer)
{
    heap_block_t *block;
    if (!initialized || pointer == NULL) return;
    if ((uintptr_t)pointer < KHEAP_BASE + HEADER_SIZE ||
        (uintptr_t)pointer >= KHEAP_BASE + mapped_bytes) return;
    block = (heap_block_t *)((uintptr_t)pointer - HEADER_SIZE);
    if (block->magic != BLOCK_MAGIC || block->free) return;
    block->free = 1;

    if (block->next != NULL && block->next->magic == BLOCK_MAGIC && block->next->free)
    {
        heap_block_t *next = block->next;
        block->size += next->size;
        block->next = next->next;
        if (block->next != NULL) block->next->previous = block;
        next->magic = 0;
    }
    if (block->previous != NULL && block->previous->magic == BLOCK_MAGIC && block->previous->free)
    {
        heap_block_t *previous = block->previous;
        previous->size += block->size;
        previous->next = block->next;
        if (previous->next != NULL) previous->next->previous = previous;
        block->magic = 0;
    }
}

size_t kheap_get_mapped_bytes(void)
{
    return mapped_bytes;
}

size_t kheap_get_free_bytes(void)
{
    size_t total = 0;
    for (heap_block_t *block = first_block; block != NULL; block = block->next)
        if (block->magic == BLOCK_MAGIC && block->free && block->size >= HEADER_SIZE)
            total += block->size - HEADER_SIZE;
    return total;
}
