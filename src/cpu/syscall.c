#include <stdint.h>
#include <stddef.h>
#include <syscall.h>
#include <serial.h>
#include <console.h>
#include <keyboard.h>
#include <pit.h>
#include <vmm.h>
#include <vfs.h>

#define IA32_EFER          0xC0000080U
#define IA32_STAR          0xC0000081U
#define IA32_LSTAR         0xC0000082U
#define IA32_FMASK         0xC0000084U
#define IA32_GS_BASE       0xC0000101U
#define IA32_KERNEL_GS_BASE 0xC0000102U
#define EFER_SCE           (1ULL << 0)
#define RFLAGS_TF          (1ULL << 8)
#define RFLAGS_IF          (1ULL << 9)
#define RFLAGS_DF          (1ULL << 10)
#define RFLAGS_AC          (1ULL << 18)

#define SYSCALL_EXIT_MAGIC 0xFFFFFFFFFFFFFFFEULL

static uint8_t syscall_stack[16384] __attribute__((aligned(16)));

typedef struct {
    uint64_t user_rsp;
    uint64_t kernel_rsp;
    uint64_t user_rip;
    uint64_t user_rflags;
    uint64_t return_value;
} syscall_cpu_data_t;

static syscall_cpu_data_t syscall_cpu_data __attribute__((aligned(16)));

_Static_assert(offsetof(syscall_cpu_data_t, user_rsp) == 0, "GS user RSP offset mismatch");
_Static_assert(offsetof(syscall_cpu_data_t, kernel_rsp) == 8, "GS kernel RSP offset mismatch");
_Static_assert(offsetof(syscall_cpu_data_t, user_rip) == 16, "GS user RIP offset mismatch");
_Static_assert(offsetof(syscall_cpu_data_t, user_rflags) == 24, "GS user RFLAGS offset mismatch");
_Static_assert(offsetof(syscall_cpu_data_t, return_value) == 32, "GS return value offset mismatch");

extern void syscall_entry(void);

static void write_msr(uint32_t msr, uint64_t value)
{
    uint32_t low = (uint32_t)value;
    uint32_t high = (uint32_t)(value >> 32);
    __asm__ volatile ("wrmsr" : : "c"(msr), "a"(low), "d"(high) : "memory");
}

static uint64_t read_msr(uint32_t msr)
{
    uint32_t low, high;
    __asm__ volatile ("rdmsr" : "=a"(low), "=d"(high) : "c"(msr));
    return ((uint64_t)high << 32) | low;
}

static int cpu_has_syscall(void)
{
    uint32_t eax = 0x80000000U, ebx, ecx, edx;
    __asm__ volatile ("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    if (eax < 0x80000001U)
        return 0;
    eax = 0x80000001U;
    __asm__ volatile ("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    return (edx & (1U << 11)) != 0;
}

int syscall_init(void)
{
    uint64_t efer;
    if (!cpu_has_syscall())
        return 0;

    efer = read_msr(IA32_EFER);
    write_msr(IA32_EFER, efer | EFER_SCE);

    syscall_cpu_data.user_rsp = 0;
    syscall_cpu_data.kernel_rsp = (uint64_t)(uintptr_t)(syscall_stack + sizeof(syscall_stack));
    syscall_cpu_data.user_rip = 0;
    syscall_cpu_data.user_rflags = 0;
    syscall_cpu_data.return_value = 0;

    /* STAR upper base 0x10 yields SYSRET CS=0x23 and SS=0x1B. */
    write_msr(IA32_STAR, (0x10ULL << 48) | (0x08ULL << 32));
    write_msr(IA32_LSTAR, (uint64_t)(uintptr_t)syscall_entry);
    write_msr(IA32_FMASK, RFLAGS_TF | RFLAGS_IF | RFLAGS_DF | RFLAGS_AC);

    /* Kernel GS is installed by SWAPGS on entry; user GS remains zero. */
    write_msr(IA32_GS_BASE, 0);
    write_msr(IA32_KERNEL_GS_BASE, (uint64_t)(uintptr_t)&syscall_cpu_data);
    return 1;
}

/*
 * The syscall entry path runs on the current task's private kernel stack.
 * On this uniprocessor kernel, interrupts remain masked until SYSRET, so the
 * per-CPU GS scratch area can safely point at the selected task's stack top.
 */
int syscall_set_kernel_stack(uint64_t stack_top)
{
    if (stack_top == 0 || (stack_top & 0xFULL) != 0)
        return 0;

    syscall_cpu_data.kernel_rsp = stack_top;
    return 1;
}

static void output_character(char character)
{
    if (character == '\n')
        serial_write_char('\r');
    serial_write_char(character);
}

static int copy_user_path(uint64_t user_address, char path[MAFIA_SYSCALL_MAX_PATH])
{
    if (user_address == 0) return 0;
    for (uint64_t i=0;i<MAFIA_SYSCALL_MAX_PATH;i++) {
        uint64_t address=user_address+i;
        if (address<user_address || !vmm_user_range_accessible(address,1,0)) return 0;
        path[i]=*(const char *)(uintptr_t)address;
        if (path[i]=='\0') return i!=0;
    }
    path[MAFIA_SYSCALL_MAX_PATH-1]='\0';
    return 0;
}

uint64_t syscall_dispatch(uint64_t number, uint64_t arg1, uint64_t arg2,
                          uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
    (void)arg3;
    (void)arg4;
    (void)arg5;
    switch (number) {
        case MAFIA_SYS_EXIT:
            return SYSCALL_EXIT_MAGIC;
        case MAFIA_SYS_PUTCHAR:
            output_character((char)(arg1 & 0xFF));
            return 0;
        case MAFIA_SYS_WRITE: {
            const char *user_text = (const char *)(uintptr_t)arg1;
            uint64_t length = arg2;
            if (length > MAFIA_SYSCALL_MAX_WRITE ||
                (length != 0 && !vmm_user_range_accessible(arg1, length, 0)))
                return (uint64_t)-1;
            for (uint64_t i = 0; i < length; ++i)
                output_character(user_text[i]);
            return length;
        }
        case MAFIA_SYS_READ_CHAR: {
            char character;
            if (!keyboard_read_char(&character))
                return 0;
            return (uint64_t)(uint8_t)character;
        }
        case MAFIA_SYS_GET_TICKS:
            return pit_get_ticks();
        case MAFIA_SYS_CLEAR:
            console_clear();
            return 0;
        case MAFIA_SYS_FS_CREATE: {
            char path[MAFIA_SYSCALL_MAX_PATH];
            return copy_user_path(arg1,path) && vfs_create(path) ? 0 : (uint64_t)-1;
        }
        case MAFIA_SYS_FS_MKDIR: {
            char path[MAFIA_SYSCALL_MAX_PATH];
            return copy_user_path(arg1,path) && vfs_mkdir(path) ? 0 : (uint64_t)-1;
        }
        case MAFIA_SYS_FS_READ: {
            char path[MAFIA_SYSCALL_MAX_PATH]; uint32_t bytes=0;
            if (!copy_user_path(arg1,path) || arg3==0 || arg3>MAFIA_SYSCALL_MAX_IO ||
                !vmm_user_range_accessible(arg2,arg3,1)) return (uint64_t)-1;
            if (!vfs_read(path,(void *)(uintptr_t)arg2,(uint32_t)arg3,&bytes)) return (uint64_t)-1;
            return bytes;
        }
        case MAFIA_SYS_FS_WRITE: {
            char path[MAFIA_SYSCALL_MAX_PATH];
            if (!copy_user_path(arg1,path) || arg3>MAFIA_SYSCALL_MAX_IO ||
                (arg3 && !vmm_user_range_accessible(arg2,arg3,0))) return (uint64_t)-1;
            return vfs_write(path,(const void *)(uintptr_t)arg2,(uint32_t)arg3) ? arg3 : (uint64_t)-1;
        }
        case MAFIA_SYS_FS_LIST: {
            char path[MAFIA_SYSCALL_MAX_PATH]; uint32_t bytes=0;
            if (!copy_user_path(arg1,path) || arg3==0 || arg3>MAFIA_SYSCALL_MAX_IO ||
                !vmm_user_range_accessible(arg2,arg3,1)) return (uint64_t)-1;
            if (!vfs_list(path,(char *)(uintptr_t)arg2,(uint32_t)arg3,&bytes)) return (uint64_t)-1;
            return bytes;
        }
        case MAFIA_SYS_FS_REMOVE: {
            char path[MAFIA_SYSCALL_MAX_PATH];
            return copy_user_path(arg1,path) && vfs_remove(path) ? 0 : (uint64_t)-1;
        }
        case MAFIA_SYS_FS_EXISTS: {
            char path[MAFIA_SYSCALL_MAX_PATH];
            return copy_user_path(arg1,path) && vfs_exists(path) ? 1 : 0;
        }
        default:
            return (uint64_t)-1;
    }
}
