#ifndef MAFIA_GDT_H
#define MAFIA_GDT_H

#include <stdint.h>

int gdt_init(void);
void gdt_set_kernel_stack(uint64_t stack_top);
uint64_t gdt_get_kernel_stack(void);

#endif
