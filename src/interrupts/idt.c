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

static const char *exception_name(uint64_t vector)
{
    static const char *const names[32] = {
        "Divide Error", "Debug", "Non-Maskable Interrupt", "Breakpoint",
        "Overflow", "Bound Range Exceeded", "Invalid Opcode", "Device Not Available",
        "Double Fault", "Coprocessor Segment Overrun", "Invalid TSS", "Segment Not Present",
        "Stack-Segment Fault", "General Protection Fault", "Page Fault", "Reserved",
        "x87 Floating-Point Exception", "Alignment Check", "Machine Check", "SIMD Floating-Point Exception",
        "Virtualization Exception", "Control Protection Exception", "Reserved", "Reserved",
        "Reserved", "Reserved", "Reserved", "Reserved",
        "Hypervisor Injection Exception", "VMM Communication Exception", "Security Exception", "Reserved"
    };

    return vector < 32 ? names[vector] : "Unknown Exception";
}

static void fatal_exception(const interrupt_frame_t *frame)
{
    /* A panic path must not be interrupted while it is reporting the fault. */
    __asm__ volatile ("cli" ::: "memory");

    serial_write("\n========== KERNEL PANIC ==========\n");
    serial_write("CPU exception: ");
    serial_write(exception_name(frame->vector));
    serial_write("\nVector: ");
    serial_write_hex(frame->vector);
    serial_write("\nError code: ");
    serial_write_hex(frame->error_code);

    if (frame->vector == 14) {
        uint64_t fault_address;
        __asm__ volatile ("mov %%cr2, %0" : "=r"(fault_address));
        serial_write("\nPage-fault address (CR2): ");
        serial_write_hex(fault_address);
        serial_write("\nPage-fault cause: ");
        serial_write((frame->error_code & 1ULL) ? "protection violation" : "not-present page");
        serial_write((frame->error_code & 2ULL) ? ", write" : ", read");
        serial_write((frame->error_code & 4ULL) ? ", user mode" : ", supervisor mode");
        if (frame->error_code & (1ULL << 3)) serial_write(", reserved-bit violation");
        if (frame->error_code & (1ULL << 4)) serial_write(", instruction fetch");
        if (frame->error_code & (1ULL << 5)) serial_write(", protection key");
        if (frame->error_code & (1ULL << 6)) serial_write(", shadow stack");
        if (frame->error_code & (1ULL << 15)) serial_write(", SGX violation");
    }

    serial_write("\nRIP: ");
    serial_write_hex(frame->rip);
    serial_write("\nCS: ");
    serial_write_hex(frame->cs);
    serial_write("\nRFLAGS: ");
    serial_write_hex(frame->rflags);
    serial_write("\nRAX: ");
    serial_write_hex(frame->rax);
    serial_write("\nRBX: ");
    serial_write_hex(frame->rbx);
    serial_write("\nRCX: ");
    serial_write_hex(frame->rcx);
    serial_write("\nRDX: ");
    serial_write_hex(frame->rdx);
    serial_write("\nRSI: ");
    serial_write_hex(frame->rsi);
    serial_write("\nRDI: ");
    serial_write_hex(frame->rdi);
    serial_write("\nRBP: ");
    serial_write_hex(frame->rbp);
    serial_write("\nR8: ");
    serial_write_hex(frame->r8);
    serial_write("\nR9: ");
    serial_write_hex(frame->r9);
    serial_write("\nR10: ");
    serial_write_hex(frame->r10);
    serial_write("\nR11: ");
    serial_write_hex(frame->r11);
    serial_write("\nR12: ");
    serial_write_hex(frame->r12);
    serial_write("\nR13: ");
    serial_write_hex(frame->r13);
    serial_write("\nR14: ");
    serial_write_hex(frame->r14);
    serial_write("\nR15: ");
    serial_write_hex(frame->r15);

    if ((frame->cs & 3ULL) == 3ULL) {
        serial_write("\nUser RSP: ");
        serial_write_hex(frame->rsp);
        serial_write("\nUser SS: ");
        serial_write_hex(frame->ss);
    }

    serial_write("\nSystem halted.\n");
    for (;;)
        __asm__ volatile ("hlt");
}

interrupt_frame_t *interrupt_dispatch(interrupt_frame_t *frame)
{
    if (frame == NULL) {
        serial_write("FATAL: null interrupt frame.\n");
        __asm__ volatile ("cli");
        for (;;) __asm__ volatile ("hlt");
    }

    if (frame->vector < 32) {
        if ((frame->cs & 3ULL) == 3ULL) {
            serial_write("\nUser-mode exception: terminating the faulting process.\nVector: ");
            serial_write_hex(frame->vector);
            serial_write("\nError code: ");
            serial_write_hex(frame->error_code);
            if (frame->vector == 14) {
                uint64_t fault_address;
                __asm__ volatile ("mov %%cr2, %0" : "=r"(fault_address));
                serial_write("\nUser page-fault address (CR2): ");
                serial_write_hex(fault_address);
            }
            serial_write("\n");
            interrupt_frame_t *next = scheduler_on_user_exception(frame);
            if (next != NULL)
                return next;
            serial_write("FATAL: could not isolate user-mode exception.\n");
        }
        fatal_exception(frame);
    }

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
