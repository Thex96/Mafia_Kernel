#include <stdint.h>
#include <stddef.h>
#include <usermode.h>
#include <vmm.h>
#include <pmm.h>
#include <serial.h>

#define USER_CODE_BASE  0x0000008000000000ULL
#define USER_STACK_BASE 0x0000008000002000ULL
#define USER_STACK_TOP  (USER_STACK_BASE + VMM_PAGE_SIZE - 8ULL)
#define USER_CODE_FLAGS (VMM_FLAG_PRESENT | VMM_FLAG_USER)
#define USER_STACK_FLAGS (VMM_FLAG_PRESENT | VMM_FLAG_USER | VMM_FLAG_WRITABLE | VMM_FLAG_NO_EXECUTE)

extern const uint8_t user_test_blob_start[];
extern const uint8_t user_test_blob_end[];
extern void user_mode_enter(uint64_t instruction_pointer, uint64_t stack_pointer);

uint64_t usermode_kernel_rsp;
uint64_t usermode_kernel_rip;

static uint64_t user_code_physical;
static uint64_t user_stack_physical;

int usermode_run_test(void)
{
    size_t code_size = (size_t)(user_test_blob_end - user_test_blob_start);
    uint8_t *code_memory;
    uint8_t *stack_memory;

    if (code_size == 0 || code_size > VMM_PAGE_SIZE)
        return 0;

    user_code_physical = pmm_alloc_page();
    user_stack_physical = pmm_alloc_page();
    if (user_code_physical == 0 || user_stack_physical == 0) {
        if (user_code_physical) (void)pmm_free_page(user_code_physical);
        if (user_stack_physical) (void)pmm_free_page(user_stack_physical);
        return 0;
    }

    code_memory = (uint8_t *)pmm_phys_to_virt(user_code_physical);
    stack_memory = (uint8_t *)pmm_phys_to_virt(user_stack_physical);
    if (code_memory == NULL || stack_memory == NULL) {
        (void)pmm_free_page(user_code_physical);
        (void)pmm_free_page(user_stack_physical);
        return 0;
    }

    for (size_t i = 0; i < VMM_PAGE_SIZE; ++i) {
        code_memory[i] = 0x90;
        stack_memory[i] = 0;
    }
    for (size_t i = 0; i < code_size; ++i)
        code_memory[i] = user_test_blob_start[i];

    if (!vmm_map_page(USER_CODE_BASE, user_code_physical, USER_CODE_FLAGS)) {
        (void)pmm_free_page(user_code_physical);
        (void)pmm_free_page(user_stack_physical);
        return 0;
    }
    if (!vmm_map_page(USER_STACK_BASE, user_stack_physical, USER_STACK_FLAGS)) {
        (void)vmm_unmap_page(USER_CODE_BASE);
        (void)pmm_free_page(user_code_physical);
        (void)pmm_free_page(user_stack_physical);
        return 0;
    }

    {
        uint64_t translated;
        if (!vmm_translate(USER_CODE_BASE, &translated) ||
            (translated & ~(VMM_PAGE_SIZE - 1ULL)) != user_code_physical ||
            !vmm_translate(USER_STACK_BASE, &translated) ||
            (translated & ~(VMM_PAGE_SIZE - 1ULL)) != user_stack_physical) {
            (void)vmm_unmap_page(USER_CODE_BASE);
            (void)vmm_unmap_page(USER_STACK_BASE);
            (void)pmm_free_page(user_code_physical);
            (void)pmm_free_page(user_stack_physical);
            return 0;
        }
    }

    serial_write("Entering ring 3 user-mode SYSCALL test...\n");
    user_mode_enter(USER_CODE_BASE, USER_STACK_TOP);
    serial_write("Returned safely from ring 3 to kernel mode.\n");

    if (!vmm_unmap_page(USER_CODE_BASE) || !vmm_unmap_page(USER_STACK_BASE))
        return 0;
    if (!pmm_free_page(user_code_physical) || !pmm_free_page(user_stack_physical))
        return 0;
    user_code_physical = 0;
    user_stack_physical = 0;
    return 1;
}
