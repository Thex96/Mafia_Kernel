#include <stdint.h>
#include <stddef.h>
#include <process.h>
#include <elf64.h>
#include <vmm.h>
#include <pmm.h>
#include <task.h>

#define USER_STACK_TOP 0x00007ffffff00000ULL

static uint64_t next_process_id = 1;

static void clear_process(process_t *process)
{
    uint8_t *bytes = (uint8_t *)process;
    for (size_t i = 0; i < sizeof(*process); ++i) bytes[i] = 0;
}

static int release_user_range(process_t *process,
                              uint64_t start, uint64_t end)
{
    if (start >= end) return 1;
    for (uint64_t address = start; address < end; address += VMM_PAGE_SIZE) {
        uint64_t physical;
        if (vmm_translate_in(&process->address_space, address, &physical)) {
            if (!vmm_unmap_page_in(&process->address_space, address))
                return 0;
            if (!pmm_free_page(physical & ~(VMM_PAGE_SIZE - 1)))
                return 0;
        }
        if (address > UINT64_MAX - VMM_PAGE_SIZE) return 0;
    }
    return 1;
}

int process_create_elf(process_t *process, const void *image, size_t image_size)
{
    elf64_image_info_t loaded;
    uint64_t stack_bytes = PROCESS_USER_STACK_PAGES * VMM_PAGE_SIZE;

    if (process == NULL || image == NULL ||
        process->address_space.root_physical != 0)
        return 0;
    clear_process(process);

    if (!vmm_address_space_create(&process->address_space))
        return 0;

    if (!elf64_load(&process->address_space, image, image_size, &loaded))
        goto failure;

    process->image = loaded;
    process->entry_point = loaded.entry;

    process->stack_top = USER_STACK_TOP;
    process->stack_bottom = USER_STACK_TOP - stack_bytes;

    /* Keep both the stack and its unmapped guard page reserved. */
    for (uint16_t i = 0; i < process->image.segment_count; ++i) {
        uint64_t guard_bottom = process->stack_bottom - VMM_PAGE_SIZE;
        if (process->image.segments[i].start < process->stack_top &&
            guard_bottom < process->image.segments[i].end)
            goto failure;
    }

    for (uint64_t address = process->stack_bottom;
         address < process->stack_top;
         address += VMM_PAGE_SIZE) {
        uint64_t physical = pmm_alloc_page();
        void *page;

        if (physical == 0)
            goto failure;

        if (!vmm_map_page_in(&process->address_space, address, physical,
                             VMM_FLAG_PRESENT | VMM_FLAG_USER |
                             VMM_FLAG_WRITABLE | VMM_FLAG_NO_EXECUTE)) {
            (void)pmm_free_page(physical);
            goto failure;
        }

        page = pmm_phys_to_virt(physical);
        if (page == NULL)
            goto failure;

        for (size_t i = 0; i < VMM_PAGE_SIZE; ++i)
            ((uint8_t *)page)[i] = 0;
    }

    process->pid = next_process_id++;
    if (process->pid == 0) process->pid = next_process_id++;
    /* SysV AMD64 requires RSP == 8 (mod 16) at function entry. */
    process->user_stack_pointer = process->stack_top - sizeof(uint64_t);
    process->state = PROCESS_READY;
    return 1;

failure:
    (void)process_destroy(process);
    return 0;
}

int process_destroy(process_t *process)
{
    uint64_t root;

    if (process == NULL || process->address_space.root_physical == 0 ||
        process->state == PROCESS_RUNNING ||
        !task_process_can_destroy(process))
        return 0;

    root = process->address_space.root_physical;
    /* The scheduler, not process_destroy(), owns CR3 transitions. Refuse to
       tear down a page table that is still active on this CPU. */
    if (vmm_get_root_physical() == root)
        return 0;

    for (uint16_t i = 0; i < process->image.segment_count; ++i) {
        if (!release_user_range(process, process->image.segments[i].start,
                                process->image.segments[i].end))
            return 0;
    }

    if (process->stack_top > process->stack_bottom &&
        !release_user_range(process, process->stack_bottom,
                            process->stack_top))
        return 0;

    if (!vmm_address_space_destroy(&process->address_space))
        return 0;

    process->state = PROCESS_TERMINATED;
    process->pid = 0;
    process->entry_point = 0;
    process->user_stack_pointer = 0;
    process->stack_bottom = 0;
    process->stack_top = 0;
    for (size_t i = 0; i < sizeof(process->image); ++i)
        ((uint8_t *)&process->image)[i] = 0;
    return 1;
}
