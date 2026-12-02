#include <stdint.h>
#include <apic.h>
#include <boot_info.h>
#include <vmm.h>

#define IA32_APIC_BASE_MSR 0x1B
#define APIC_BASE_ENABLE   (1ULL << 11)
#define APIC_X2APIC_ENABLE (1ULL << 10)
#define APIC_PHYS_MASK     0x000ffffffffff000ULL

#define APIC_LVT_LINT0     0x350
#define APIC_DELIVERY_EXTINT (7U << 8)
#define APIC_DELIVERY_MASK   (7U << 8)
#define APIC_LVT_MASKED      (1U << 16)

#define APIC_MMIO_VIRTUAL 0xffffc30000000000ULL

static uint64_t read_msr(uint32_t msr)
{
    uint32_t low, high;
    __asm__ volatile ("rdmsr" : "=a"(low), "=d"(high) : "c"(msr));
    return ((uint64_t)high << 32) | low;
}

static void write_msr(uint32_t msr, uint64_t value)
{
    uint32_t low = (uint32_t)value;
    uint32_t high = (uint32_t)(value >> 32);
    __asm__ volatile ("wrmsr" : : "c"(msr), "a"(low), "d"(high) : "memory");
}

static int cpu_has_apic(void)
{
    uint32_t eax = 1, ebx, ecx, edx;
    __asm__ volatile ("cpuid"
                      : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    return (edx & (1U << 9)) != 0;
}

int apic_enable_legacy_pic(void)
{
    uint64_t apic_msr;
    uint64_t physical_base;
    uint64_t page_base;
    uint64_t virtual_page;
    uint64_t offset;
    volatile uint32_t *lvt0;
    uint32_t value;

    if (!cpu_has_apic())
        return 0;

    apic_msr = read_msr(IA32_APIC_BASE_MSR);
    if ((apic_msr & APIC_X2APIC_ENABLE) != 0)
        return 0;

    if ((apic_msr & APIC_BASE_ENABLE) == 0) {
        apic_msr |= APIC_BASE_ENABLE;
        write_msr(IA32_APIC_BASE_MSR, apic_msr);
    }

    physical_base = apic_msr & APIC_PHYS_MASK;
    page_base = physical_base & ~(VMM_PAGE_SIZE - 1);
    offset = physical_base - page_base;

    if (page_base > UINT64_MAX - VMM_PAGE_SIZE)
        return 0;

    virtual_page = APIC_MMIO_VIRTUAL;
    if (!vmm_map_page(virtual_page, page_base,
                      VMM_FLAG_PRESENT | VMM_FLAG_WRITABLE |
                      VMM_FLAG_NO_EXECUTE | VMM_FLAG_WRITE_THROUGH |
                      VMM_FLAG_CACHE_DISABLE))
        return 0;

    lvt0 = (volatile uint32_t *)(uintptr_t)
        (virtual_page + offset + APIC_LVT_LINT0);

    value = *lvt0;
    value &= ~(APIC_DELIVERY_MASK | APIC_LVT_MASKED);
    value |= APIC_DELIVERY_EXTINT;
    *lvt0 = value;

    __asm__ volatile ("mfence" ::: "memory");
    if ((*lvt0 & (APIC_DELIVERY_MASK | APIC_LVT_MASKED)) !=
        APIC_DELIVERY_EXTINT) {
        (void)vmm_unmap_page(virtual_page);
        return 0;
    }

    return 1;
}
