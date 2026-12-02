BITS 64
DEFAULT REL

SECTION .text
GLOBAL gdt_load
GLOBAL tss_load

gdt_load:
    lgdt [rdi]
    push qword 0x08
    lea rax, [rel .reload_cs]
    push rax
    retfq
.reload_cs:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    xor eax, eax
    mov fs, ax
    mov gs, ax
    ret

tss_load:
    ltr di
    ret
