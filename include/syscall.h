#ifndef MAFIA_SYSCALL_H
#define MAFIA_SYSCALL_H

#include <stdint.h>

#define MAFIA_SYS_EXIT 0ULL
#define MAFIA_SYS_PUTCHAR 1ULL

int syscall_init(void);
uint64_t syscall_dispatch(uint64_t number, uint64_t argument);

#endif
