BITS 64
DEFAULT REL

SECTION .text
GLOBAL syscall_entry
EXTERN syscall_dispatch
EXTERN usermode_kernel_rsp
EXTERN usermode_kernel_rip
EXTERN task_exit_from_syscall

syscall_entry:
    swapgs
    mov [gs:0], rsp              ; preserve user RSP
    mov rsp, [gs:8]              ; current task's kernel stack
    mov [gs:16], rcx             ; user return RIP
    mov [gs:24], r11             ; user RFLAGS

    ; Save all general-purpose registers. The offsets below are relative to
    ; the saved R15 at the bottom of this frame.
    push rax
    push rbx
    push rcx
    push rdx
    push rbp
    push rsi
    push rdi
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15

    mov r12, rsp
    and rsp, -16
    mov rdi, [r12 + 112]         ; syscall number (saved RAX)
    mov rsi, [r12 + 64]          ; arg1 (saved RDI)
    mov rdx, [r12 + 72]          ; arg2 (saved RSI)
    mov rcx, [r12 + 88]          ; arg3 (saved RDX)
    mov r8,  [r12 + 40]          ; arg4 (saved R10)
    mov r9,  [r12 + 56]          ; arg5 (saved R8)
    call syscall_dispatch
    cmp rax, -2
    je syscall_exit_to_kernel

    mov [gs:32], rax             ; preserve syscall return value
    mov rsp, r12
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdi
    pop rsi
    pop rbp
    pop rdx
    pop rcx
    pop rbx
    pop rax

    mov rax, [gs:32]
    mov rcx, [gs:16]
    mov r11, [gs:24]
    mov rsp, [gs:0]
    swapgs
    o64 sysret

syscall_exit_to_kernel:
    call task_exit_from_syscall
    test eax, eax
    jnz .process_exited

    ; Legacy Ring 3 demonstration: return to its saved ring-0 continuation.
    swapgs
    mov rsp, [rel usermode_kernel_rsp]
    jmp qword [rel usermode_kernel_rip]

.process_exited:
    cli
.halt_forever:
    hlt
    jmp .halt_forever
