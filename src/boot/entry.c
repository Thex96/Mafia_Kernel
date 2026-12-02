#include <stdint.h>
#include <stddef.h>
#include <limine.h>
#include <serial.h>
#include <console.h>
#include <boot_info.h>
#include <limine_adapter.h>
#include <pmm.h>
#include <vmm.h>
#include <kheap.h>
#include <gdt.h>
#include <idt.h>
#include <pic.h>
#include <pit.h>
#include <apic.h>
#include <task.h>
#include <keyboard.h>
#include <usermode.h>
#include <syscall.h>
#include <ata.h>
#include <vfs.h>
#include <process.h>

#define LIMINE_MEMMAP_MAX_ENTRIES 1024
#define PAGE_SIZE 4096ULL

/* Limine request section markers */
__attribute__((used, section(".limine_requests_start")))
static volatile uint64_t limine_requests_start_marker[] =
    LIMINE_REQUESTS_START_MARKER;

/* Request Limine base revision 5 */
__attribute__((used, section(".limine_requests")))
static volatile uint64_t limine_base_revision[3] =
    LIMINE_BASE_REVISION(5);

/* Request bootloader information */
__attribute__((used, section(".limine_requests")))
volatile struct limine_bootloader_info_request bootloader_info_request = {
    .id = LIMINE_BOOTLOADER_INFO_REQUEST_ID,
    .revision = 0,
    .response = NULL
};

/* Request Higher Half Direct Map information */
__attribute__((used, section(".limine_requests")))
volatile struct limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST_ID,
    .revision = 0,
    .response = NULL
};

/* Request physical memory map */
__attribute__((used, section(".limine_requests")))
volatile struct limine_memmap_request memmap_request = {
    .id = LIMINE_MEMMAP_REQUEST_ID,
    .revision = 0,
    .response = NULL
};

/* Request kernel executable address information */
__attribute__((used, section(".limine_requests")))
volatile struct limine_executable_address_request executable_address_request = {
    .id = LIMINE_EXECUTABLE_ADDRESS_REQUEST_ID,
    .revision = 0,
    .response = NULL
};

/* Request framebuffer information */
__attribute__((used, section(".limine_requests")))
volatile struct limine_framebuffer_request framebuffer_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST_ID,
    .revision = 0,
    .response = NULL
};

/* End of Limine request section */
__attribute__((used, section(".limine_requests_end")))
static volatile uint64_t limine_requests_end_marker[] =
    LIMINE_REQUESTS_END_MARKER;

static int limine_validate_base_revision(void)
{
    if (!LIMINE_BASE_REVISION_SUPPORTED(limine_base_revision))
    {
        return 0;
    }

    if (!LIMINE_LOADED_BASE_REVISION_VALID(limine_base_revision))
    {
        return 0;
    }

    return 1;
}

static void limine_print_bootloader_info(void)
{
    if (bootloader_info_request.response == NULL)
    {
        serial_write("ERROR: Bootloader information unavailable.\n");
        return;
    }

    struct limine_bootloader_info_response *response =
        bootloader_info_request.response;

    if (response->name == NULL || response->version == NULL)
    {
        serial_write("ERROR: Invalid bootloader information.\n");
        return;
    }

    serial_write("Bootloader: ");
    serial_write(response->name);

    serial_write("\nBootloader version: ");
    serial_write(response->version);

    serial_write("\n");
}

static void limine_print_hhdm_info(void)
{
    if (hhdm_request.response == NULL)
    {
        serial_write("ERROR: HHDM information unavailable.\n");
        return;
    }

    struct limine_hhdm_response *response =
        hhdm_request.response;

    serial_write("HHDM offset: ");
    serial_write_hex(response->offset);
    serial_write("\n");
}

static void limine_print_executable_address(void)
{
    if (executable_address_request.response == NULL)
    {
        serial_write("ERROR: Executable address information unavailable.\n");
        return;
    }

    struct limine_executable_address_response *response =
        executable_address_request.response;

    serial_write("Kernel physical base: ");
    serial_write_hex(response->physical_base);

    serial_write("\nKernel virtual base: ");
    serial_write_hex(response->virtual_base);

    serial_write("\n");
}

static const char *limine_memmap_type_name(uint64_t type)
{
    switch (type)
    {
        case LIMINE_MEMMAP_USABLE:
            return "USABLE";

        case LIMINE_MEMMAP_RESERVED:
            return "RESERVED";

        case LIMINE_MEMMAP_ACPI_RECLAIMABLE:
            return "ACPI_RECLAIMABLE";

        case LIMINE_MEMMAP_ACPI_NVS:
            return "ACPI_NVS";

        case LIMINE_MEMMAP_BAD_MEMORY:
            return "BAD_MEMORY";

        case LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE:
            return "BOOTLOADER_RECLAIMABLE";

        case LIMINE_MEMMAP_EXECUTABLE_AND_MODULES:
            return "KERNEL_AND_MODULES";

        case LIMINE_MEMMAP_FRAMEBUFFER:
            return "FRAMEBUFFER";

        case LIMINE_MEMMAP_RESERVED_MAPPED:
            return "RESERVED_MAPPED";

        default:
            return "UNKNOWN";
    }
}

typedef struct
{
    uint64_t usable_bytes;
    uint64_t reclaimable_bytes;
    uint64_t highest_address;
    uint64_t usable_regions;
    uint64_t reclaimable_regions;
} limine_memmap_stats_t;

static int limine_memmap_is_protected(uint64_t type)
{
    return type == LIMINE_MEMMAP_USABLE ||
           type == LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE;
}

static int limine_audit_memmap(
    const struct limine_memmap_response *response,
    limine_memmap_stats_t *stats)
{
    if (response == NULL || stats == NULL)
    {
        serial_write("ERROR: Invalid memory map arguments.\n");
        return 0;
    }

    if (response->entries == NULL)
    {
        serial_write("ERROR: Memory map entries array is NULL.\n");
        return 0;
    }

    if (response->entry_count == 0 ||
        response->entry_count > LIMINE_MEMMAP_MAX_ENTRIES)
    {
        serial_write("ERROR: Invalid memory map entry count.\n");
        return 0;
    }

    stats->usable_bytes = 0;
    stats->reclaimable_bytes = 0;
    stats->highest_address = 0;
    stats->usable_regions = 0;
    stats->reclaimable_regions = 0;

    uint64_t previous_base = 0;

    /* Pass 1: Validate entries and calculate memory totals. */
    for (uint64_t i = 0; i < response->entry_count; i++)
    {
        const struct limine_memmap_entry *entry =
            response->entries[i];

        if (entry == NULL)
        {
            serial_write("ERROR: Null memory map entry.\n");
            return 0;
        }

        if (entry->length == 0)
        {
            serial_write("ERROR: Zero-length memory region.\n");
            return 0;
        }

        if (entry->length > UINT64_MAX - entry->base)
        {
            serial_write("ERROR: Memory address overflow.\n");
            return 0;
        }

        uint64_t end = entry->base + entry->length;

        if (i > 0 && entry->base < previous_base)
        {
            serial_write("ERROR: Memory map is not sorted.\n");
            return 0;
        }

        if (limine_memmap_is_protected(entry->type))
        {
            if ((entry->base % PAGE_SIZE) != 0 ||
                (entry->length % PAGE_SIZE) != 0)
            {
                serial_write("ERROR: Invalid region alignment.\n");
                return 0;
            }
        }

        if (end > stats->highest_address)
        {
            stats->highest_address = end;
        }

        if (entry->type == LIMINE_MEMMAP_USABLE)
        {
            if (entry->length >
                UINT64_MAX - stats->usable_bytes)
            {
                serial_write("ERROR: Usable memory total overflow.\n");
                return 0;
            }

            stats->usable_bytes += entry->length;
            stats->usable_regions++;
        }
        else if (entry->type ==
                 LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE)
        {
            if (entry->length >
                UINT64_MAX - stats->reclaimable_bytes)
            {
                serial_write("ERROR: Reclaimable memory total overflow.\n");
                return 0;
            }

            stats->reclaimable_bytes += entry->length;
            stats->reclaimable_regions++;
        }

        previous_base = entry->base;
    }

    /*
     * Pass 2: Verify that usable and reclaimable
     * regions do not overlap any other entry.
     */
    for (uint64_t i = 0; i < response->entry_count; i++)
    {
        const struct limine_memmap_entry *a =
            response->entries[i];

        if (!limine_memmap_is_protected(a->type))
        {
            continue;
        }

        uint64_t a_end = a->base + a->length;

        for (uint64_t j = 0; j < response->entry_count; j++)
        {
            if (i == j)
            {
                continue;
            }

            const struct limine_memmap_entry *b =
                response->entries[j];

            uint64_t b_end = b->base + b->length;

            if (a->base < b_end && b->base < a_end)
            {
                serial_write(
                    "ERROR: Protected memory region overlaps another entry.\n");
                return 0;
            }
        }
    }

    return 1;
}

static void limine_print_memmap(void)
{
    struct limine_memmap_response *response =
        memmap_request.response;

    limine_memmap_stats_t stats;

    if (!limine_audit_memmap(response, &stats))
    {
        serial_write("Memory map audit FAILED.\n");
        return;
    }

    serial_write("\nMemory map audit PASSED.\n");

    serial_write("\nMemory map statistics\n");
    serial_write("---------------------\n");

    serial_write("Total entries: ");
    serial_write_hex(response->entry_count);

    serial_write("\nUsable regions: ");
    serial_write_hex(stats.usable_regions);

    serial_write("\nUsable memory (bytes): ");
    serial_write_hex(stats.usable_bytes);

    serial_write("\nReclaimable regions: ");
    serial_write_hex(stats.reclaimable_regions);

    serial_write("\nReclaimable memory (bytes): ");
    serial_write_hex(stats.reclaimable_bytes);

    serial_write("\nHighest physical address (exclusive): ");
    serial_write_hex(stats.highest_address);

    serial_write("\n");

    serial_write("\nPhysical memory map\n");
    serial_write("-------------------\n");

    for (uint64_t i = 0; i < response->entry_count; i++)
    {
        const struct limine_memmap_entry *entry =
            response->entries[i];

        serial_write("\nEntry ");
        serial_write_hex(i);

        serial_write("\nBase: ");
        serial_write_hex(entry->base);

        serial_write("\nLength: ");
        serial_write_hex(entry->length);

        serial_write("\nType: ");
        serial_write(limine_memmap_type_name(entry->type));

        serial_write("\n");
    }
}

static void kernel_halt(void)
{
    for (;;)
        __asm__ volatile ("cli; hlt");
}

static int test_pmm(void)
{
    uint64_t initial_free = pmm_get_free_pages();
    uint64_t page_a;
    uint64_t page_b;
    uint64_t page_c;
    volatile uint64_t *memory_a;
    volatile uint64_t *memory_b;
    volatile uint64_t *memory_c;
    const boot_memory_region_t *map = boot_info_memory_regions();
    size_t map_count = boot_info_memory_region_count();
    uint64_t reserved_page = 0;
    uint64_t first_usable_base = 0;

    serial_write("\nPMM validation tests\n");
    serial_write("-------------------\n");

    if (initial_free < 3)
    {
        serial_write("FAIL: Insufficient free pages for PMM tests.\n");
        return 0;
    }

    for (size_t i = 0; i < map_count; i++)
    {
        if (map[i].type == BOOT_MEMORY_USABLE && first_usable_base == 0)
            first_usable_base = map[i].base;

        if (map[i].type == BOOT_MEMORY_RESERVED &&
            map[i].base != 0 &&
            (map[i].base % PMM_PAGE_SIZE) == 0 &&
            map[i].length >= PMM_PAGE_SIZE)
            reserved_page = map[i].base;
    }

    if (first_usable_base == 0 ||
        pmm_free_page(first_usable_base) != 0)
    {
        serial_write("FAIL: PMM allowed a bitmap metadata page to be freed.\n");
        return 0;
    }
    serial_write("Bitmap metadata protection PASSED.\n");

    if (reserved_page == 0 || pmm_free_page(reserved_page) != 0)
    {
        serial_write("FAIL: PMM accepted a non-usable physical page.\n");
        return 0;
    }
    serial_write("Non-usable memory protection PASSED.\n");

    page_a = pmm_alloc_page();
    page_b = pmm_alloc_page();
    page_c = pmm_alloc_page();

    if (page_a == 0 || page_b == 0 || page_c == 0 ||
        page_a == page_b || page_a == page_c || page_b == page_c)
    {
        serial_write("FAIL: PMM returned invalid or duplicate pages.\n");
        return 0;
    }

    if ((page_a % PMM_PAGE_SIZE) != 0 ||
        (page_b % PMM_PAGE_SIZE) != 0 ||
        (page_c % PMM_PAGE_SIZE) != 0)
    {
        serial_write("FAIL: PMM returned an unaligned page.\n");
        return 0;
    }

    if (pmm_get_free_pages() != initial_free - 3)
    {
        serial_write("FAIL: Allocation accounting is incorrect.\n");
        return 0;
    }
    serial_write("Unique allocation, alignment, and accounting PASSED.\n");

    memory_a = (volatile uint64_t *)pmm_phys_to_virt(page_a);
    memory_b = (volatile uint64_t *)pmm_phys_to_virt(page_b);
    memory_c = (volatile uint64_t *)pmm_phys_to_virt(page_c);

    if (memory_a == NULL || memory_b == NULL || memory_c == NULL)
    {
        serial_write("FAIL: Allocated page could not be mapped through HHDM.\n");
        return 0;
    }

    memory_a[0] = 0x4D41464941504131ULL;
    memory_b[0] = 0x4D41464941504232ULL;
    memory_c[0] = 0x4D41464941504333ULL;

    if (memory_a[0] != 0x4D41464941504131ULL ||
        memory_b[0] != 0x4D41464941504232ULL ||
        memory_c[0] != 0x4D41464941504333ULL)
    {
        serial_write("FAIL: Physical page read/write verification failed.\n");
        return 0;
    }
    serial_write("HHDM physical page read/write PASSED.\n");

    if (pmm_free_page(page_a) != 1 ||
        pmm_free_page(page_a) != 0)
    {
        serial_write("FAIL: Free or double-free protection failed.\n");
        return 0;
    }

    if (pmm_phys_to_virt(page_a) != NULL)
    {
        serial_write("FAIL: PMM mapped a page after it was freed.\n");
        return 0;
    }

    if (pmm_free_page(page_b) != 1 || pmm_free_page(page_c) != 1)
    {
        serial_write("FAIL: Could not release allocated test pages.\n");
        return 0;
    }

    if (pmm_free_page(page_b + 1) != 0)
    {
        serial_write("FAIL: PMM accepted an unaligned physical address.\n");
        return 0;
    }

    if (pmm_get_free_pages() != initial_free)
    {
        serial_write("FAIL: Free-page accounting did not return to baseline.\n");
        return 0;
    }

    if (pmm_init() != 0)
    {
        serial_write("FAIL: PMM allowed a second initialisation.\n");
        return 0;
    }

    serial_write("Free, double-free, invalid-address, and re-init tests PASSED.\n");
    serial_write("All PMM validation tests PASSED.\n");
    return 1;
}


#define PMM_STRESS_PAGES 128
static uint64_t stress_pages[PMM_STRESS_PAGES];

static int test_pmm_stress(void)
{
    uint64_t baseline = pmm_get_free_pages();
    size_t allocated = 0;

    serial_write("\nPMM multi-region stress test\n");
    for (size_t i = 0; i < PMM_STRESS_PAGES; i++)
    {
        uint64_t page = pmm_alloc_page();
        if (page == 0) break;
        stress_pages[allocated++] = page;
        for (size_t j = 0; j < i; j++)
        {
            if (stress_pages[j] == page)
            {
                serial_write("FAIL: Stress allocation returned a duplicate page.\n");
                goto cleanup_failure;
            }
        }
        volatile uint64_t *word = (volatile uint64_t *)pmm_phys_to_virt(page);
        if (word == NULL)
        {
            serial_write("FAIL: Stress page did not resolve through HHDM.\n");
            goto cleanup_failure;
        }
        *word = 0x4D41464941535400ULL ^ (uint64_t)i;
    }

    if (allocated != PMM_STRESS_PAGES)
    {
        serial_write("FAIL: Could not allocate the complete stress batch.\n");
        goto cleanup_failure;
    }
    for (size_t i = 0; i < allocated; i++)
    {
        volatile uint64_t *word = (volatile uint64_t *)pmm_phys_to_virt(stress_pages[i]);
        if (word == NULL || *word != (0x4D41464941535400ULL ^ (uint64_t)i))
        {
            serial_write("FAIL: Stress page contents were corrupted.\n");
            goto cleanup_failure;
        }
    }
    for (size_t i = 0; i < allocated; i++)
        if (!pmm_free_page(stress_pages[i]))
        {
            serial_write("FAIL: Could not release stress allocation.\n");
            goto cleanup_failure;
        }
    if (pmm_get_free_pages() != baseline)
    {
        serial_write("FAIL: Stress test did not restore free-page accounting.\n");
        return 0;
    }
    serial_write("128-page uniqueness, data-integrity, and release test PASSED.\n");
    return 1;

cleanup_failure:
    for (size_t i = 0; i < allocated; i++)
        (void)pmm_free_page(stress_pages[i]);
    return 0;
}

static int test_vmm(void)
{
    const uint64_t test_virtual = 0xffffc10000000000ULL;
    uint64_t physical = pmm_alloc_page();
    uint64_t translated = 0;
    serial_write("\nVirtual memory manager tests\n");
    if (physical == 0) return 0;
    if (!vmm_map_page(test_virtual, physical,
                      VMM_FLAG_PRESENT | VMM_FLAG_WRITABLE | VMM_FLAG_NO_EXECUTE))
    {
        (void)pmm_free_page(physical);
        serial_write("FAIL: VMM could not map a test page.\n");
        return 0;
    }
    if (!vmm_translate(test_virtual + 0x123, &translated) ||
        translated != physical + 0x123)
    {
        (void)vmm_unmap_page(test_virtual);
        (void)pmm_free_page(physical);
        serial_write("FAIL: VMM translation returned an incorrect address.\n");
        return 0;
    }
    *(volatile uint64_t *)(uintptr_t)test_virtual = 0x564D4D5445535431ULL;
    if (*(volatile uint64_t *)(uintptr_t)test_virtual != 0x564D4D5445535431ULL)
    {
        (void)vmm_unmap_page(test_virtual);
        (void)pmm_free_page(physical);
        serial_write("FAIL: VMM mapped memory read/write failed.\n");
        return 0;
    }
    if (!vmm_unmap_page(test_virtual) ||
        vmm_translate(test_virtual, &translated))
    {
        (void)pmm_free_page(physical);
        serial_write("FAIL: VMM unmap verification failed.\n");
        return 0;
    }
    if (!pmm_free_page(physical)) return 0;
    serial_write("VMM map, translation, access, and unmap PASSED.\n");
    return 1;
}

static int test_vmm_address_spaces(void)
{
    const uint64_t user_virtual = 0x0000000000400000ULL;
    const uint64_t expected = 0x4153504143455445ULL;
    vmm_address_space_t user_space = {0};
    vmm_address_space_t kernel_space = {0};
    uint64_t physical = pmm_alloc_page();
    uint64_t translated = 0;
    int result = 0;

    serial_write("\nVirtual address-space isolation tests\n");
    if (physical == 0 || !vmm_address_space_create(&user_space))
        goto cleanup;

    kernel_space.root_physical = vmm_get_kernel_root_physical();
    if (!vmm_map_page_in(&user_space, user_virtual, physical,
                         VMM_FLAG_PRESENT | VMM_FLAG_WRITABLE |
                         VMM_FLAG_USER | VMM_FLAG_NO_EXECUTE))
        goto cleanup;

    if (!vmm_translate_in(&user_space, user_virtual, &translated) ||
        translated != physical)
        goto cleanup;

    if (!vmm_address_space_switch(&user_space))
        goto cleanup;

    *(volatile uint64_t *)(uintptr_t)user_virtual = expected;

    if (!vmm_address_space_switch(&kernel_space))
        kernel_halt();

    {
        volatile uint64_t *direct =
            (volatile uint64_t *)pmm_phys_to_virt(physical);
        if (direct == NULL || *direct != expected)
            goto cleanup;
    }

    if (!vmm_unmap_page_in(&user_space, user_virtual))
        goto cleanup;

    if (!pmm_free_page(physical))
        goto cleanup;
    physical = 0;

    if (!vmm_address_space_destroy(&user_space))
        goto cleanup;

    result = 1;

cleanup:
    /* Never leave the CPU executing with the temporary user page tables. */
    if (vmm_get_root_physical() == user_space.root_physical &&
        user_space.root_physical != 0) {
        kernel_space.root_physical = vmm_get_kernel_root_physical();
        if (!vmm_address_space_switch(&kernel_space))
            kernel_halt();
    }

    if (user_space.root_physical != 0) {
        uint64_t old_physical;
        if (vmm_translate_in(&user_space, user_virtual, &old_physical)) {
            (void)vmm_unmap_page_in(&user_space, user_virtual);
            if (physical == 0)
                physical = old_physical & ~(VMM_PAGE_SIZE - 1);
        }
        if (physical != 0)
            (void)pmm_free_page(physical);
        (void)vmm_address_space_destroy(&user_space);
    } else if (physical != 0) {
        (void)pmm_free_page(physical);
    }

    if (result)
        serial_write("Independent address-space creation, mapping, switching, and teardown PASSED.\n");
    else
        serial_write("FAIL: Independent address-space test failed.\n");
    return result;
}

typedef struct __attribute__((packed)) {
    uint8_t ident[16];
    uint16_t type;
    uint16_t machine;
    uint32_t version;
    uint64_t entry;
    uint64_t phoff;
    uint64_t shoff;
    uint32_t flags;
    uint16_t ehsize;
    uint16_t phentsize;
    uint16_t phnum;
    uint16_t shentsize;
    uint16_t shnum;
    uint16_t shstrndx;
} test_elf64_header_t;

typedef struct __attribute__((packed)) {
    uint32_t type;
    uint32_t flags;
    uint64_t offset;
    uint64_t vaddr;
    uint64_t paddr;
    uint64_t filesz;
    uint64_t memsz;
    uint64_t align;
} test_elf64_program_header_t;

static int test_elf_process_lifecycle(void)
{
    static uint8_t image[0x1004];
    static const uint8_t payload[4] = {0x90, 0x90, 0x90, 0xc3};
    const uint64_t expected_entry = 0x0000000000400000ULL;
    test_elf64_header_t *header = (test_elf64_header_t *)(void *)image;
    test_elf64_program_header_t *program =
        (test_elf64_program_header_t *)(void *)(image + sizeof(*header));
    process_t process = {0};
    uint64_t free_before = pmm_get_free_pages();
    uint64_t physical, root;
    const uint8_t *loaded;
    int ok = 0;

    serial_write("\nELF64 loader and process lifecycle tests\n");

    for (size_t i = 0; i < sizeof(image); ++i) image[i] = 0;
    header->ident[0] = 0x7f;
    header->ident[1] = 'E';
    header->ident[2] = 'L';
    header->ident[3] = 'F';
    header->ident[4] = 2;
    header->ident[5] = 1;
    header->ident[6] = 1;
    header->type = 2;       /* ET_EXEC */
    header->machine = 62;    /* EM_X86_64 */
    header->version = 1;
    header->entry = expected_entry;
    header->phoff = sizeof(*header);
    header->ehsize = sizeof(*header);
    header->phentsize = sizeof(*program);
    header->phnum = 1;

    program->type = 1;       /* PT_LOAD */
    program->flags = 5;      /* PF_R | PF_X */
    program->offset = 0x1000;
    program->vaddr = expected_entry;
    program->filesz = sizeof(payload);
    program->memsz = VMM_PAGE_SIZE;
    program->align = VMM_PAGE_SIZE;
    for (size_t i = 0; i < sizeof(payload); ++i)
        image[0x1000 + i] = payload[i];

    if (!process_create_elf(&process, image, sizeof(image)))
        goto cleanup;
    if (process.state != PROCESS_READY || process.entry_point != expected_entry ||
        process.user_stack_pointer != process.stack_top - sizeof(uint64_t))
        goto cleanup;

    if (!vmm_translate_in(&process.address_space, expected_entry, &physical))
        goto cleanup;
    loaded = (const uint8_t *)pmm_phys_to_virt(physical & ~(VMM_PAGE_SIZE - 1));
    if (loaded == NULL)
        goto cleanup;
    for (size_t i = 0; i < sizeof(payload); ++i)
        if (loaded[i] != payload[i]) goto cleanup;

    /* The page immediately below the user stack is an unmapped guard page. */
    if (vmm_translate_in(&process.address_space,
                         process.stack_bottom - VMM_PAGE_SIZE, &physical))
        goto cleanup;

    /* A second create must not overwrite or leak the live process address space. */
    root = process.address_space.root_physical;
    if (process_create_elf(&process, image, sizeof(image)) ||
        process.address_space.root_physical != root)
        goto cleanup;

    if (!process_destroy(&process) ||
        process.address_space.root_physical != 0 ||
        pmm_get_free_pages() != free_before)
        goto cleanup;

    /* Unsupported dynamic-linker metadata must fail without leaking pages. */
    program->type = 3; /* PT_INTERP */
    if (process_create_elf(&process, image, sizeof(image)) ||
        process.address_space.root_physical != 0 ||
        pmm_get_free_pages() != free_before)
        goto cleanup;

    /* An image must not occupy the reserved stack or its guard page. */
    program->type = 1; /* PT_LOAD */
    program->vaddr = 0x00007fffffef7000ULL; /* stack guard page */
    header->entry = program->vaddr;
    if (process_create_elf(&process, image, sizeof(image)) ||
        process.address_space.root_physical != 0 ||
        pmm_get_free_pages() != free_before)
        goto cleanup;

    /* Malformed ELF metadata must be rejected without allocating/leaking pages. */
    program->vaddr = expected_entry;
    header->entry = expected_entry;
    header->phnum = 129;
    if (process_create_elf(&process, image, sizeof(image)) ||
        process.address_space.root_physical != 0 ||
        pmm_get_free_pages() != free_before)
        goto cleanup;
    header->phnum = 1;

    program->filesz = VMM_PAGE_SIZE + 1;
    program->memsz = VMM_PAGE_SIZE;
    if (process_create_elf(&process, image, sizeof(image)) ||
        process.address_space.root_physical != 0 ||
        pmm_get_free_pages() != free_before)
        goto cleanup;
    program->filesz = sizeof(payload);

    program->flags = 7; /* Writable + executable must be rejected. */
    if (process_create_elf(&process, image, sizeof(image)) ||
        process.address_space.root_physical != 0 ||
        pmm_get_free_pages() != free_before)
        goto cleanup;
    program->flags = 5;

    program->vaddr = 0x0000800000000000ULL; /* First non-user canonical address. */
    header->entry = program->vaddr;
    if (process_create_elf(&process, image, sizeof(image)) ||
        process.address_space.root_physical != 0 ||
        pmm_get_free_pages() != free_before)
        goto cleanup;

    /* The ELF parser must reject a truncated program-header table. */
    if (process_create_elf(&process, image, sizeof(*header)) ||
        process.address_space.root_physical != 0 ||
        pmm_get_free_pages() != free_before)
        goto cleanup;

    ok = 1;

cleanup:
    if (process.address_space.root_physical != 0)
        (void)process_destroy(&process);
    if (ok)
        serial_write("Static ELF load, malformed-image rejection, stack guard, process ownership, and teardown PASSED.\n");
    else
        serial_write("FAIL: ELF64 loader or process lifecycle test failed.\n");
    return ok;
}


static int test_user_process_execution(void)
{
    static uint8_t image[0x1000 + 256];
    static const char message[] = "ELF PROCESS OK\n";
    test_elf64_header_t *header = (test_elf64_header_t *)(void *)image;
    test_elf64_program_header_t *program =
        (test_elf64_program_header_t *)(void *)(image + sizeof(*header));
    process_t process = {0};
    uint64_t free_before = pmm_get_free_pages();
    size_t cursor = 0;

    serial_write("\nStarting isolated ELF user-process execution test...\n");
    for (size_t i = 0; i < sizeof(image); ++i)
        image[i] = 0;

    /* Emit: mov eax, SYS_PUTCHAR; mov edi, character; syscall. */
    for (size_t i = 0; i < sizeof(message) - 1; ++i) {
        image[0x1000 + cursor++] = 0xB8;
        image[0x1000 + cursor++] = 0x01;
        image[0x1000 + cursor++] = 0x00;
        image[0x1000 + cursor++] = 0x00;
        image[0x1000 + cursor++] = 0x00;
        image[0x1000 + cursor++] = 0xBF;
        image[0x1000 + cursor++] = (uint8_t)message[i];
        image[0x1000 + cursor++] = 0x00;
        image[0x1000 + cursor++] = 0x00;
        image[0x1000 + cursor++] = 0x00;
        image[0x1000 + cursor++] = 0x0F;
        image[0x1000 + cursor++] = 0x05;
    }

    /* Keep the process in Ring 3 long enough to be preempted by the PIT. */
    image[0x1000 + cursor++] = 0xB9; /* mov ecx, 50,000,000 */
    image[0x1000 + cursor++] = 0x80;
    image[0x1000 + cursor++] = 0xF0;
    image[0x1000 + cursor++] = 0xFA;
    image[0x1000 + cursor++] = 0x02;
    image[0x1000 + cursor++] = 0xFF; /* dec ecx */
    image[0x1000 + cursor++] = 0xC9;
    image[0x1000 + cursor++] = 0x75; /* jnz -3 */
    image[0x1000 + cursor++] = 0xFC;

    /* SYS_EXIT; the scheduler must switch away and reap this process. */
    image[0x1000 + cursor++] = 0xB8;
    image[0x1000 + cursor++] = 0x00;
    image[0x1000 + cursor++] = 0x00;
    image[0x1000 + cursor++] = 0x00;
    image[0x1000 + cursor++] = 0x00;
    image[0x1000 + cursor++] = 0x0F;
    image[0x1000 + cursor++] = 0x05;
    image[0x1000 + cursor++] = 0xEB;
    image[0x1000 + cursor++] = 0xFE;

    header->ident[0] = 0x7f;
    header->ident[1] = 'E';
    header->ident[2] = 'L';
    header->ident[3] = 'F';
    header->ident[4] = 2;
    header->ident[5] = 1;
    header->ident[6] = 1;
    header->type = 2;
    header->machine = 62;
    header->version = 1;
    header->entry = 0x0000000000400000ULL;
    header->phoff = sizeof(*header);
    header->ehsize = sizeof(*header);
    header->phentsize = sizeof(*program);
    header->phnum = 1;

    program->type = 1;
    program->flags = 5;
    program->offset = 0x1000;
    program->vaddr = header->entry;
    program->filesz = cursor;
    program->memsz = VMM_PAGE_SIZE;
    program->align = VMM_PAGE_SIZE;

    if (!process_create_elf(&process, image, 0x1000 + cursor))
        return 0;
    if (task_create_process(&process) < 0) {
        (void)process_destroy(&process);
        return 0;
    }

    /* A process attached to a live task must not be destroyed or attached
       to a second task. These checks protect ownership before execution. */
    if (process_destroy(&process) || task_create_process(&process) >= 0) {
        serial_write("FAIL: live process ownership checks failed.\n");
        return 0;
    }

    while (process.state != PROCESS_TERMINATED)
        __asm__ volatile ("sti; hlt" ::: "memory");
    __asm__ volatile ("cli" ::: "memory");

    if (process.address_space.root_physical != 0 ||
        process.user_ticks == 0 || pmm_get_free_pages() != free_before) {
        serial_write("FAIL: scheduled ELF process execution, preemption, or cleanup failed.\n");
        return 0;
    }

    serial_write("Scheduled ELF user execution, Ring 3 preemption, syscall exit, and deferred cleanup PASSED.\n");
    return 1;
}

static int test_user_process_fault_isolation(void)
{
    static uint8_t image[0x1000 + 32];
    test_elf64_header_t *header = (test_elf64_header_t *)(void *)image;
    test_elf64_program_header_t *program =
        (test_elf64_program_header_t *)(void *)(image + sizeof(*header));
    process_t process = {0};
    uint64_t free_before = pmm_get_free_pages();
    size_t cursor = 0;

    serial_write("\nStarting Ring 3 fault-isolation test...\n");
    for (size_t i = 0; i < sizeof(image); ++i)
        image[i] = 0;

    /* movabs rax, 0x0000600000000000; mov byte [rax], 0xAA.
       The user-mode store must raise #PF (user, write, not-present). */
    image[0x1000 + cursor++] = 0x48;
    image[0x1000 + cursor++] = 0xB8;
    {
        const uint64_t bad_address = 0x0000600000000000ULL;
        for (size_t i = 0; i < sizeof(bad_address); ++i)
            image[0x1000 + cursor++] = (uint8_t)(bad_address >> (i * 8));
    }
    image[0x1000 + cursor++] = 0xC6;
    image[0x1000 + cursor++] = 0x00;
    image[0x1000 + cursor++] = 0xAA;
    image[0x1000 + cursor++] = 0xEB;
    image[0x1000 + cursor++] = 0xFE;

    header->ident[0] = 0x7f;
    header->ident[1] = 'E';
    header->ident[2] = 'L';
    header->ident[3] = 'F';
    header->ident[4] = 2;
    header->ident[5] = 1;
    header->ident[6] = 1;
    header->type = 2;
    header->machine = 62;
    header->version = 1;
    header->entry = 0x0000000000400000ULL;
    header->phoff = sizeof(*header);
    header->ehsize = sizeof(*header);
    header->phentsize = sizeof(*program);
    header->phnum = 1;

    program->type = 1;
    program->flags = 5;
    program->offset = 0x1000;
    program->vaddr = header->entry;
    program->filesz = cursor;
    program->memsz = VMM_PAGE_SIZE;
    program->align = VMM_PAGE_SIZE;

    if (!process_create_elf(&process, image, 0x1000 + cursor))
        return 0;
    if (task_create_process(&process) < 0) {
        (void)process_destroy(&process);
        return 0;
    }

    while (process.state != PROCESS_TERMINATED)
        __asm__ volatile ("sti; hlt" ::: "memory");
    __asm__ volatile ("cli" ::: "memory");

    if (process.address_space.root_physical != 0 ||
        scheduler_get_current_id() != 0 ||
        pmm_get_free_pages() != free_before) {
        serial_write("FAIL: Ring 3 fault isolation or deferred cleanup failed.\n");
        return 0;
    }

    serial_write("Ring 3 page-fault isolation, kernel continuation, and deferred process cleanup PASSED.\n");
    return 1;
}

static int test_user_filesystem_syscalls(void)
{
    enum {
        TEST_CODE_BASE = 0x00400000ULL,
        TEST_DATA_BASE = 0x00401000ULL,
        TEST_PATH_OFFSET = 0x000,
        TEST_WRITE_OFFSET = 0x100,
        TEST_READ_OFFSET = 0x200,
        TEST_LIST_OFFSET = 0x300
    };
    static uint8_t image[0x2001];
    static const uint8_t payload[] = "Mafia user filesystem syscall integration passed.";
    static const char path[] = "/B5INT.TXT";
    test_elf64_header_t *header = (test_elf64_header_t *)(void *)image;
    test_elf64_program_header_t *program =
        (test_elf64_program_header_t *)(void *)(image + sizeof(*header));
    process_t process = {0};
    vmm_address_space_t kernel_space = {0};
    uint64_t free_before = pmm_get_free_pages();
    uint64_t data_physical = 0;
    uint8_t *data_page;
    uint64_t result;
    int switched = 0;
    int file_created = 0;
    int ok = 0;

    serial_write("\nUser-process to filesystem syscall integration test\n");
    for (size_t i = 0; i < sizeof(image); ++i)
        image[i] = 0;

    header->ident[0] = 0x7f;
    header->ident[1] = 'E';
    header->ident[2] = 'L';
    header->ident[3] = 'F';
    header->ident[4] = 2;
    header->ident[5] = 1;
    header->ident[6] = 1;
    header->type = 2;
    header->machine = 62;
    header->version = 1;
    header->entry = TEST_CODE_BASE;
    header->phoff = sizeof(*header);
    header->ehsize = sizeof(*header);
    header->phentsize = sizeof(*program);
    header->phnum = 2;

    /* Executable, read-only code page. The test invokes dispatch directly
       while this process address space is active; it does not execute code. */
    program[0].type = 1;
    program[0].flags = 5;
    program[0].offset = 0x1000;
    program[0].vaddr = TEST_CODE_BASE;
    program[0].filesz = 1;
    program[0].memsz = VMM_PAGE_SIZE;
    program[0].align = VMM_PAGE_SIZE;
    image[0x1000] = 0xC3;

    /* Separate writable user page for syscall paths and I/O buffers. */
    program[1].type = 1;
    program[1].flags = 6;
    program[1].offset = 0x2000;
    program[1].vaddr = TEST_DATA_BASE;
    program[1].filesz = 0;
    program[1].memsz = VMM_PAGE_SIZE;
    program[1].align = VMM_PAGE_SIZE;

    if (!process_create_elf(&process, image, sizeof(image)))
        goto cleanup;
    if (!vmm_translate_in(&process.address_space, TEST_DATA_BASE,
                          &data_physical))
        goto cleanup;
    data_page = (uint8_t *)pmm_phys_to_virt(
        data_physical & ~(VMM_PAGE_SIZE - 1ULL));
    if (data_page == NULL)
        goto cleanup;

    for (size_t i = 0; i < sizeof(path); ++i)
        data_page[TEST_PATH_OFFSET + i] = (uint8_t)path[i];
    data_page[0x80] = '/';
    data_page[0x81] = '\0';
    for (size_t i = 0; i < sizeof(payload); ++i)
        data_page[TEST_WRITE_OFFSET + i] = payload[i];

    kernel_space.root_physical = vmm_get_kernel_root_physical();
    if (kernel_space.root_physical == 0 ||
        !vmm_address_space_switch(&process.address_space))
        goto cleanup;
    switched = 1;

    /* The chosen test filename may remain from an earlier QEMU run. */
    if (vfs_exists(path) && !vfs_remove(path))
        goto cleanup;

    result = syscall_dispatch(MAFIA_SYS_FS_CREATE,
                              TEST_DATA_BASE + TEST_PATH_OFFSET, 0, 0, 0, 0);
    if (result != 0)
        goto cleanup;
    file_created = 1;

    result = syscall_dispatch(MAFIA_SYS_FS_WRITE,
                              TEST_DATA_BASE + TEST_PATH_OFFSET,
                              TEST_DATA_BASE + TEST_WRITE_OFFSET,
                              sizeof(payload), 0, 0);
    if (result != sizeof(payload))
        goto cleanup;

    result = syscall_dispatch(MAFIA_SYS_FS_READ,
                              TEST_DATA_BASE + TEST_PATH_OFFSET,
                              TEST_DATA_BASE + TEST_READ_OFFSET,
                              sizeof(payload), 0, 0);
    if (result != sizeof(payload))
        goto cleanup;
    for (size_t i = 0; i < sizeof(payload); ++i)
        if (data_page[TEST_READ_OFFSET + i] != payload[i])
            goto cleanup;

    result = syscall_dispatch(MAFIA_SYS_FS_LIST,
                              TEST_DATA_BASE + 0x80,
                              TEST_DATA_BASE + TEST_LIST_OFFSET,
                              512, 0, 0);
    if (result == (uint64_t)-1 || result == 0 || result > 512)
        goto cleanup;
    {
        static const char listed_name[] = "B5INT.TXT";
        int found = 0;
        for (uint64_t i = 0; i + sizeof(listed_name) - 1 <= result; ++i) {
            size_t j;
            for (j = 0; j < sizeof(listed_name) - 1; ++j)
                if (data_page[TEST_LIST_OFFSET + i + j] !=
                    (uint8_t)listed_name[j])
                    break;
            if (j == sizeof(listed_name) - 1) {
                found = 1;
                break;
            }
        }
        if (!found)
            goto cleanup;
    }

    result = syscall_dispatch(MAFIA_SYS_FS_EXISTS,
                              TEST_DATA_BASE + TEST_PATH_OFFSET, 0, 0, 0, 0);
    if (result != 1)
        goto cleanup;

    /* Invalid/unmapped user buffers must be rejected before dereferencing. */
    result = syscall_dispatch(MAFIA_SYS_FS_READ,
                              TEST_DATA_BASE + TEST_PATH_OFFSET,
                              TEST_DATA_BASE + VMM_PAGE_SIZE,
                              sizeof(payload), 0, 0);
    if (result != (uint64_t)-1)
        goto cleanup;
    /* A mapped but read-only code page must also be rejected as a destination. */
    result = syscall_dispatch(MAFIA_SYS_FS_READ,
                              TEST_DATA_BASE + TEST_PATH_OFFSET,
                              TEST_CODE_BASE,
                              sizeof(payload), 0, 0);
    if (result != (uint64_t)-1)
        goto cleanup;
    /* Invalid user path pointers must fail without a kernel page fault. */
    result = syscall_dispatch(MAFIA_SYS_FS_EXISTS,
                              TEST_DATA_BASE + VMM_PAGE_SIZE,
                              0, 0, 0, 0);
    if (result != 0)
        goto cleanup;

    /* Invalid syscall numbers and malformed ranges must fail safely. */
    result = syscall_dispatch(UINT64_MAX, 0, 0, 0, 0, 0);
    if (result != (uint64_t)-1)
        goto cleanup;
    result = syscall_dispatch(MAFIA_SYS_FS_WRITE,
                              TEST_DATA_BASE + TEST_PATH_OFFSET,
                              UINT64_MAX - 3ULL, 16, 0, 0);
    if (result != (uint64_t)-1)
        goto cleanup;
    result = syscall_dispatch(MAFIA_SYS_FS_READ,
                              TEST_DATA_BASE + TEST_PATH_OFFSET,
                              TEST_DATA_BASE + VMM_PAGE_SIZE - 8,
                              16, 0, 0);
    if (result != (uint64_t)-1)
        goto cleanup;
    result = syscall_dispatch(MAFIA_SYS_FS_WRITE,
                              TEST_DATA_BASE + TEST_PATH_OFFSET,
                              TEST_DATA_BASE + TEST_WRITE_OFFSET,
                              MAFIA_SYSCALL_MAX_IO + 1ULL, 0, 0);
    if (result != (uint64_t)-1)
        goto cleanup;

    /* A path without a terminator inside the ABI limit must be rejected. */
    for (size_t i = 0; i < MAFIA_SYSCALL_MAX_PATH; ++i)
        data_page[TEST_PATH_OFFSET + i] = 'A';
    result = syscall_dispatch(MAFIA_SYS_FS_EXISTS,
                              TEST_DATA_BASE + TEST_PATH_OFFSET,
                              0, 0, 0, 0);
    if (result != 0)
        goto cleanup;
    for (size_t i = 0; i < sizeof(path); ++i)
        data_page[TEST_PATH_OFFSET + i] = (uint8_t)path[i];

    result = syscall_dispatch(MAFIA_SYS_FS_REMOVE,
                              TEST_DATA_BASE + TEST_PATH_OFFSET, 0, 0, 0, 0);
    if (result != 0)
        goto cleanup;
    file_created = 0;
    result = syscall_dispatch(MAFIA_SYS_FS_EXISTS,
                              TEST_DATA_BASE + TEST_PATH_OFFSET, 0, 0, 0, 0);
    if (result != 0)
        goto cleanup;

    ok = 1;

cleanup:
    if (switched && !vmm_address_space_switch(&kernel_space))
        kernel_halt();
    if (file_created && vfs_exists(path) && !vfs_remove(path))
        ok = 0;
    if (process.address_space.root_physical != 0 &&
        !process_destroy(&process))
        ok = 0;
    if (pmm_get_free_pages() != free_before)
        ok = 0;

    if (ok)
        serial_write("User filesystem syscalls, invalid arguments, user-buffer validation, FAT16 I/O, listing, and removal PASSED.\n");
    else
        serial_write("FAIL: user-process filesystem syscall integration failed.\n");
    return ok;
}

static int test_kheap(void)
{
    uint64_t before = pmm_get_free_pages();
    unsigned char *a;
    unsigned char *b;
    unsigned char *c;
    serial_write("\nKernel heap tests\n");
    a = (unsigned char *)kheap_alloc(64);
    b = (unsigned char *)kheap_alloc(4096);
    c = (unsigned char *)kheap_alloc(9000);
    if (a == NULL || b == NULL || c == NULL)
    {
        kheap_free(a); kheap_free(b); kheap_free(c);
        serial_write("FAIL: Kernel heap allocation failed.\n");
        return 0;
    }
    a[0] = 0xA1; a[63] = 0xA2;
    b[0] = 0xB1; b[4095] = 0xB2;
    c[0] = 0xC1; c[8999] = 0xC2;
    if (a[0] != 0xA1 || a[63] != 0xA2 || b[0] != 0xB1 ||
        b[4095] != 0xB2 || c[0] != 0xC1 || c[8999] != 0xC2)
    {
        kheap_free(a); kheap_free(b); kheap_free(c);
        serial_write("FAIL: Kernel heap data integrity failed.\n");
        return 0;
    }
    kheap_free(b); kheap_free(a); kheap_free(c);
    if (kheap_get_free_bytes() == 0 || pmm_get_free_pages() > before)
    {
        serial_write("FAIL: Kernel heap free-list/accounting check failed.\n");
        return 0;
    }
    serial_write("Kernel heap allocation, page growth, data integrity, and free PASSED.\n");
    return 1;
}

static int initialize_pmm(void)
{
    serial_write("\nInitializing physical memory manager...\n");

    if (!pmm_init())
    {
        serial_write("ERROR: PMM initialization failed.\n");
        return 0;
    }

    serial_write("PMM initialized successfully.\n");
    serial_write("Total usable pages: ");
    serial_write_hex(pmm_get_total_pages());
    serial_write("\nInitially free pages: ");
    serial_write_hex(pmm_get_free_pages());
    serial_write("\n");
    return 1;
}

static volatile uint64_t worker_a_count;
static volatile uint64_t worker_b_count;

static void worker_a(void *argument)
{
    (void)argument;
    for (;;) {
        ++worker_a_count;
        __asm__ volatile ("pause");
    }
}

static void worker_b(void *argument)
{
    (void)argument;
    for (;;) {
        ++worker_b_count;
        __asm__ volatile ("pause");
    }
}

/* Mafia kernel entry point */
void _start(void)
{
    serial_init();

    if (!limine_validate_base_revision())
    {
        serial_write("ERROR: Limine base revision validation failed.\n");
        kernel_halt();
    }

    serial_write("Limine base revision validated.\n");

    if (!limine_adapter_init())
    {
        serial_write("ERROR: Boot information initialization failed.\n");
        kernel_halt();
    }

    serial_write("Boot information initialized successfully.\n");
    if (console_init()) {
        console_write("Mafia kernel console\nKernel console online\n\n");
        serial_write("Framebuffer text console initialized.\n");
    } else {
        serial_write("Framebuffer text console unavailable; serial fallback active.\n");
    }
    if (boot_info_framebuffer() != NULL) {
        const boot_framebuffer_info_t *fb = boot_info_framebuffer();
        serial_write("Framebuffer: ");
        serial_write_hex(fb->width);
        serial_write(" x ");
        serial_write_hex(fb->height);
        serial_write(" @ ");
        serial_write_hex(fb->bpp);
        serial_write(" bpp\n");
    } else {
        serial_write("Framebuffer unavailable; serial output remains active.\n");
    }
    serial_write("Copied memory regions: ");
    serial_write_hex(boot_info_memory_region_count());
    serial_write("\nKernel physical end: ");
    serial_write_hex(boot_info_kernel_physical_end());
    serial_write("\n");

    limine_print_bootloader_info();
    limine_print_hhdm_info();
    limine_print_executable_address();
    limine_print_memmap();

    if (!initialize_pmm() || !test_pmm() || !test_pmm_stress())
        kernel_halt();

    serial_write("\nInitializing virtual memory manager...\n");
    if (!vmm_init())
    {
        serial_write("ERROR: VMM initialization failed.\n");
        kernel_halt();
    }
    serial_write("VMM initialized; active Limine page tables retained.\n");
    if (!test_vmm() || !test_vmm_address_spaces() ||
        !test_elf_process_lifecycle()) kernel_halt();

    serial_write("\nInitializing kernel heap...\n");
    if (!kheap_init())
    {
        serial_write("ERROR: Kernel heap initialization failed.\n");
        kernel_halt();
    }
    serial_write("Kernel heap initialized.\n");
    if (!test_kheap()) kernel_halt();

    serial_write("\nInitializing GDT and TSS...\n");
    if (!gdt_init()) {
        serial_write("ERROR: GDT/TSS initialization failed.\n");
        kernel_halt();
    }
    serial_write("GDT loaded and TSS task register activated.\n");

    if (!syscall_init()) {
        serial_write("ERROR: SYSCALL/SYSRET initialization failed.\n");
        kernel_halt();
    }
    serial_write("SYSCALL/SYSRET MSRs configured.\n");

    serial_write("\nInitializing IDT...\n");
    if (!idt_init()) {
        serial_write("ERROR: IDT initialization failed.\n");
        kernel_halt();
    }
    serial_write("IDT loaded with CPU exception and legacy IRQ gates.\n");

    serial_write("\nInitializing task scheduler and keyboard...\n");
    if (!scheduler_init()) {
        serial_write("ERROR: Scheduler initialization failed.\n");
        kernel_halt();
    }
    keyboard_init();
    if (task_create(worker_a, NULL) < 0 ||
        task_create(worker_b, NULL) < 0) {
        serial_write("ERROR: Could not create scheduler test threads.\n");
        kernel_halt();
    }
    serial_write("Scheduler initialized; two worker threads created.\n");
    serial_write("PS/2 keyboard driver initialized.\n");

    serial_write("\nInitializing PIC and PIT...\n");
    pic_init();
    if (!apic_enable_legacy_pic()) {
        serial_write("ERROR: Could not configure local APIC LINT0 for legacy PIC delivery.\n");
        kernel_halt();
    }
    serial_write("Local APIC LINT0 configured for unmasked ExtINT delivery.\n");

    if (!pit_init(100)) {
        serial_write("ERROR: PIT initialization failed.\n");
        kernel_halt();
    }
    pic_set_masks(0xFC, 0xFF); /* Unmask IRQ0 (PIT) and IRQ1 (keyboard). */
    serial_write("PIC remapped; PIT configured for 100 Hz.\n");

    serial_write("Enabling interrupts; running scheduler for 100 timer ticks...\n");
    pit_wait_ticks(100);
    __asm__ volatile ("cli");
    serial_write("PIT timer interrupt test PASSED.\n");
    serial_write("Scheduler ticks: ");
    serial_write_hex(scheduler_get_ticks());
    serial_write("\nContext switches: ");
    serial_write_hex(scheduler_get_switches());
    serial_write("\nWorker A iterations: ");
    serial_write_hex(worker_a_count);
    serial_write("\nWorker B iterations: ");
    serial_write_hex(worker_b_count);
    serial_write("\n");

    if (scheduler_get_switches() == 0 ||
        worker_a_count == 0 || worker_b_count == 0) {
        serial_write("ERROR: Scheduler preemption test failed.\n");
        kernel_halt();
    }
    serial_write("Preemptive scheduler test PASSED.\n");

    if (!usermode_run_test()) {
        serial_write("ERROR: Ring 3 syscall test failed.\n");
        kernel_halt();
    }
    serial_write("Ring 3 syscall test PASSED.\n");

    if (!test_user_process_execution())
        kernel_halt();

    if (!test_user_process_fault_isolation())
        kernel_halt();

    serial_write("\nInitializing primary-master ATA PIO driver...\n");
    if (!ata_init()) {
        serial_write("ATA PIO initialization failed: no supported LBA device.\n");
        kernel_halt();
    }
    serial_write("ATA PIO device identified; sectors: ");
    serial_write_hex(ata_sector_count());
    serial_write("\n");
    if (!ata_self_test()) {
        serial_write("ATA PIO read/write self-test FAILED.\n");
        kernel_halt();
    }
    serial_write("ATA PIO sector write/read integrity test PASSED.\n");

    serial_write("\nInitializing VFS and FAT16 filesystem...\n");
    if (!vfs_self_test()) {
        serial_write("VFS/FAT16 filesystem test FAILED.\n");
        kernel_halt();
    }
    serial_write("FAT16 malformed-BPB and corrupt-chain rejection PASSED.\n");
    if (!test_user_filesystem_syscalls())
        kernel_halt();
    serial_write("FAT16 nested-directory, multi-cluster read/write, listing, removal, and path validation tests PASSED.\n");
    serial_write("VFS/FAT16 filesystem test PASSED.\n");
    serial_write("Keyboard input is enabled; press keys to queue scancodes.\n");

    serial_write("\nMafia kernel entry reached.\n");
    serial_write("Kernel entry reached.\n");
    for (;;) {
        char key;
        if (keyboard_read_char(&key)) {
            if (key == '\n') {
                serial_write("\n");
            } else {
                serial_write("Keyboard: ");
                serial_write_char(key);
                serial_write("\n");
            }
        }
        __asm__ volatile ("sti; hlt" ::: "memory");
    }
}
