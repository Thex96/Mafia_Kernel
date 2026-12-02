#ifndef MAFIA_USERMODE_H
#define MAFIA_USERMODE_H

#include <stdint.h>
#include <idt.h>

int usermode_run_test(void);

extern uint64_t usermode_kernel_rsp;
extern uint64_t usermode_kernel_rip;

#endif
