#ifndef MAFIA_USER_SYSCALL_H
#define MAFIA_USER_SYSCALL_H

#include <stdint.h>
#include <syscall_numbers.h>

/* User-space wrappers for the Mafia x86-64 syscall ABI. */
static inline uint64_t mafia_syscall5(uint64_t number,
                                     uint64_t arg1, uint64_t arg2,
                                     uint64_t arg3, uint64_t arg4,
                                     uint64_t arg5)
{
    register uint64_t rax __asm__("rax") = number;
    register uint64_t rdi __asm__("rdi") = arg1;
    register uint64_t rsi __asm__("rsi") = arg2;
    register uint64_t rdx __asm__("rdx") = arg3;
    register uint64_t r10 __asm__("r10") = arg4;
    register uint64_t r8  __asm__("r8") = arg5;
    __asm__ volatile ("syscall"
                      : "+a"(rax)
                      : "D"(rdi), "S"(rsi), "d"(rdx), "r"(r10), "r"(r8)
                      : "rcx", "r11", "memory");
    return rax;
}

static inline uint64_t mafia_putchar(char character)
{
    return mafia_syscall5(MAFIA_SYS_PUTCHAR, (uint8_t)character, 0, 0, 0, 0);
}

static inline int64_t mafia_write(const void *buffer, uint64_t length)
{
    return (int64_t)mafia_syscall5(MAFIA_SYS_WRITE,
                                   (uint64_t)(uintptr_t)buffer,
                                   length, 0, 0, 0);
}

/* Returns an unsigned character value, or zero when the queue is empty. */
static inline uint64_t mafia_read_char(void)
{
    return mafia_syscall5(MAFIA_SYS_READ_CHAR, 0, 0, 0, 0, 0);
}

static inline uint64_t mafia_get_ticks(void)
{
    return mafia_syscall5(MAFIA_SYS_GET_TICKS, 0, 0, 0, 0, 0);
}

static inline uint64_t mafia_clear_console(void)
{
    return mafia_syscall5(MAFIA_SYS_CLEAR, 0, 0, 0, 0, 0);
}

/* Path-based FAT16 operations. Paths use absolute 8.3 FAT names. */
static inline int64_t mafia_fs_create(const char *path)
{
    return (int64_t)mafia_syscall5(MAFIA_SYS_FS_CREATE, (uint64_t)(uintptr_t)path, 0, 0, 0, 0);
}
static inline int64_t mafia_fs_mkdir(const char *path)
{
    return (int64_t)mafia_syscall5(MAFIA_SYS_FS_MKDIR, (uint64_t)(uintptr_t)path, 0, 0, 0, 0);
}
static inline int64_t mafia_fs_read(const char *path, void *buffer, uint64_t capacity)
{
    return (int64_t)mafia_syscall5(MAFIA_SYS_FS_READ, (uint64_t)(uintptr_t)path,
                                   (uint64_t)(uintptr_t)buffer, capacity, 0, 0);
}
static inline int64_t mafia_fs_write(const char *path, const void *buffer, uint64_t length)
{
    return (int64_t)mafia_syscall5(MAFIA_SYS_FS_WRITE, (uint64_t)(uintptr_t)path,
                                   (uint64_t)(uintptr_t)buffer, length, 0, 0);
}
static inline int64_t mafia_fs_list(const char *path, char *buffer, uint64_t capacity)
{
    return (int64_t)mafia_syscall5(MAFIA_SYS_FS_LIST, (uint64_t)(uintptr_t)path,
                                   (uint64_t)(uintptr_t)buffer, capacity, 0, 0);
}
static inline int64_t mafia_fs_remove(const char *path)
{
    return (int64_t)mafia_syscall5(MAFIA_SYS_FS_REMOVE, (uint64_t)(uintptr_t)path, 0, 0, 0, 0);
}
static inline int64_t mafia_fs_exists(const char *path)
{
    return (int64_t)mafia_syscall5(MAFIA_SYS_FS_EXISTS, (uint64_t)(uintptr_t)path, 0, 0, 0, 0);
}

static inline void mafia_exit(void)
{
    (void)mafia_syscall5(MAFIA_SYS_EXIT, 0, 0, 0, 0, 0);
    for (;;) __asm__ volatile ("pause");
}

#endif
