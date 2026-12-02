#ifndef MAFIA_SYSCALL_H
#define MAFIA_SYSCALL_H

#include <stdint.h>
#include <syscall_numbers.h>

/* x86-64 SYSCALL ABI: number in RAX; up to five arguments in RDI, RSI,
   RDX, R10, and R8. RCX and R11 are clobbered by the instruction. */
int syscall_init(void);
int syscall_set_kernel_stack(uint64_t stack_top);
uint64_t syscall_dispatch(uint64_t number, uint64_t arg1, uint64_t arg2,
                          uint64_t arg3, uint64_t arg4, uint64_t arg5);

#endif
