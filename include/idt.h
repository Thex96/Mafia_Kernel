#ifndef MAFIA_IDT_H
#define MAFIA_IDT_H

#include <stdint.h>

typedef struct interrupt_frame {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rdi, rsi, rbp, rdx, rcx, rbx, rax;
    uint64_t vector, error_code;
    uint64_t rip, cs, rflags;
    uint64_t rsp, ss;
} interrupt_frame_t;

int idt_init(void);
interrupt_frame_t *interrupt_dispatch(interrupt_frame_t *frame);

#endif
