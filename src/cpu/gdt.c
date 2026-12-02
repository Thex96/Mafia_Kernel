#include <stdint.h>
#include <stddef.h>
#include <gdt.h>

#define GDT_ENTRIES 7
#define KERNEL_CODE_SELECTOR 0x08
#define KERNEL_DATA_SELECTOR 0x10
#define TSS_SELECTOR 0x28

typedef struct __attribute__((packed)) {
    uint32_t reserved0;
    uint64_t rsp0;
    uint64_t rsp1;
    uint64_t rsp2;
    uint64_t reserved1;
    uint64_t ist1;
    uint64_t ist2;
    uint64_t ist3;
    uint64_t ist4;
    uint64_t ist5;
    uint64_t ist6;
    uint64_t ist7;
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iomap_base;
} tss_t;

typedef struct __attribute__((packed)) {
    uint16_t limit;
    uint64_t base;
} table_pointer_t;

extern void gdt_load(const table_pointer_t *pointer);
extern void tss_load(uint16_t selector);

static uint64_t gdt[GDT_ENTRIES] __attribute__((aligned(16)));
static tss_t tss __attribute__((aligned(16)));
static uint64_t kernel_stack_top;
static uint8_t ring0_stack[16384] __attribute__((aligned(16)));
static uint8_t double_fault_stack[16384] __attribute__((aligned(16)));

static void set_tss_descriptor(uint64_t base, uint32_t limit)
{
    gdt[5] = ((uint64_t)(limit & 0xffff)) |
             ((base & 0xffffffULL) << 16) |
             (0x89ULL << 40) |
             ((uint64_t)((limit >> 16) & 0xf) << 48) |
             (((base >> 24) & 0xffULL) << 56);
    gdt[6] = base >> 32;
}

int gdt_init(void)
{
    table_pointer_t pointer;

    for (size_t i = 0; i < GDT_ENTRIES; ++i)
        gdt[i] = 0;

    /* Ring 0 and ring 3 flat descriptors for long mode. */
    gdt[1] = 0x00AF9A000000FFFFULL; /* 0x08: kernel code */
    gdt[2] = 0x00CF92000000FFFFULL; /* 0x10: kernel data */
    gdt[3] = 0x00CFF2000000FFFFULL; /* 0x18: user data, RPL 3 => 0x1B */
    gdt[4] = 0x00AFFA000000FFFFULL; /* 0x20: user code, RPL 3 => 0x23 */

    for (size_t i = 0; i < sizeof(tss); ++i)
        ((uint8_t *)&tss)[i] = 0;

    tss.rsp0 = (uint64_t)(uintptr_t)(ring0_stack + sizeof(ring0_stack));
    kernel_stack_top = tss.rsp0;
    tss.iomap_base = sizeof(tss);
    tss.ist1 = (uint64_t)(uintptr_t)(double_fault_stack + sizeof(double_fault_stack));
    set_tss_descriptor((uint64_t)(uintptr_t)&tss, sizeof(tss) - 1);

    pointer.limit = sizeof(gdt) - 1;
    pointer.base = (uint64_t)(uintptr_t)gdt;

    gdt_load(&pointer);
    tss_load(TSS_SELECTOR);
    return 1;
}

void gdt_set_kernel_stack(uint64_t stack_top)
{
    kernel_stack_top = stack_top;
    tss.rsp0 = stack_top;
}

uint64_t gdt_get_kernel_stack(void)
{
    return kernel_stack_top;
}
