#include <stdint.h>
#include <stddef.h>
#include <idt.h>
#include <pic.h>
#include <pit.h>
#include <serial.h>
#include <keyboard.h>
#include <task.h>

#define IDT_ENTRIES 256
#define KERNEL_CODE_SELECTOR 0x08

typedef struct __attribute__((packed)) {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t ist;
    uint8_t attributes;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t reserved;
} idt_gate_t;

typedef struct __attribute__((packed)) {
    uint16_t limit;
    uint64_t base;
} idtr_t;

extern void idt_load(const idtr_t *pointer);
extern void *isr_stub_table[48];
extern void isr_default_stub(void);
extern void pit_irq_handler(void);

static idt_gate_t idt[IDT_ENTRIES] __attribute__((aligned(16)));

static void idt_set_gate(uint8_t vector, void *handler, uint8_t attributes)
{
    uint64_t address = (uint64_t)(uintptr_t)handler;
    idt[vector].offset_low = (uint16_t)address;
    idt[vector].selector = KERNEL_CODE_SELECTOR;
    idt[vector].ist = 0;
    idt[vector].attributes = attributes;
    idt[vector].offset_mid = (uint16_t)(address >> 16);
    idt[vector].offset_high = (uint32_t)(address >> 32);
    idt[vector].reserved = 0;
}

int idt_init(void)
{
    idtr_t pointer;

    for (size_t i = 0; i < IDT_ENTRIES; ++i)
        idt_set_gate((uint8_t)i, isr_default_stub, 0x8E);

    for (size_t i = 0; i < 48; ++i)
        idt_set_gate((uint8_t)i, isr_stub_table[i], 0x8E);

    /* Dedicated TSS IST1 stack prevents a damaged stack causing a DF triple fault. */
    idt[8].ist = 1;

    pointer.limit = sizeof(idt) - 1;
    pointer.base = (uint64_t)(uintptr_t)idt;
    idt_load(&pointer);
    return 1;
}

static void fatal_exception(const interrupt_frame_t *frame)
{
    serial_write("\nFATAL CPU EXCEPTION\nVector: ");
    serial_write_hex(frame->vector);
    serial_write("\nError code: ");
    serial_write_hex(frame->error_code);
    serial_write("\nRIP: ");
    serial_write_hex(frame->rip);
    serial_write("\nCS: ");
    serial_write_hex(frame->cs);
    serial_write("\nRFLAGS: ");
    serial_write_hex(frame->rflags);
    serial_write("\n");
    __asm__ volatile ("cli");
    for (;;)
        __asm__ volatile ("hlt");
}

interrupt_frame_t *interrupt_dispatch(interrupt_frame_t *frame)
{
    if (frame == NULL) {
        serial_write("FATAL: null interrupt frame.\\n");
        __asm__ volatile ("cli");
        for (;;) __asm__ volatile ("hlt");
    }

    if (frame->vector < 32)
        fatal_exception(frame);

    if (frame->vector >= 32 && frame->vector <= 47) {
        uint8_t irq = (uint8_t)(frame->vector - 32);
        if (irq == 0) {
            pit_irq_handler();
            frame = scheduler_on_timer(frame);
        } else if (irq == 1) {
            keyboard_irq_handler();
        }
        pic_send_eoi(irq);
        return frame;
    }

    serial_write("Unexpected interrupt vector: ");
    serial_write_hex(frame->vector);
    serial_write("\n");
    return frame;
}
