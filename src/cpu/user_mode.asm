BITS 64
DEFAULT REL

SECTION .text
GLOBAL user_mode_enter
EXTERN usermode_kernel_rsp
EXTERN usermode_kernel_rip

user_mode_enter:
    ; Preserve SysV callee-saved registers across the privilege excursion.
    push rbx
    push rbp
    push r12
    push r13
    push r14
    push r15

    mov [usermode_kernel_rsp], rsp
    lea rax, [rel .return_to_kernel]
    mov [usermode_kernel_rip], rax

    ; IRETQ transitions from CPL0 to CPL3 using the user selectors.
    push qword 0x1B             ; user SS
    push rsi                    ; user RSP
    push qword 0x202            ; user RFLAGS
    push qword 0x23             ; user CS
    push rdi                    ; user RIP
    iretq

.return_to_kernel:
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbp
    pop rbx
    ret

SECTION .rodata
ALIGN 16
GLOBAL user_test_blob_start
GLOBAL user_test_blob_end
user_test_blob_start:
    ; Verify that a mapped user buffer can be written through SYS_WRITE.
    mov eax, 2
    lea rdi, [rel user_test_message]
    mov esi, user_test_message_end - user_test_message
    syscall
    cmp rax, user_test_message_end - user_test_message
    jne .write_failed

    ; An unmapped user pointer must be rejected, not dereferenced by the kernel.
    mov eax, 2
    xor edi, edi
    mov esi, 1
    syscall
    cmp rax, -1
    jne .write_failed

    ; The PIT is running by this point; tick count must be non-zero.
    mov eax, 4
    syscall
    test rax, rax
    jz .write_failed

    ; READ_CHAR is non-blocking and returns either zero or one byte.
    mov eax, 3
    syscall
    cmp rax, 0xFF
    ja .write_failed

    ; Keep one legacy SYS_PUTCHAR check for ABI compatibility.
    mov eax, 1
    mov edi, '!'
    syscall
    mov eax, 0
    syscall
    jmp $

.write_failed:
    mov eax, 2
    lea rdi, [rel user_test_failure]
    mov esi, user_test_failure_end - user_test_failure
    syscall
    mov eax, 0
    syscall
    jmp $

user_test_message:
    db 'USER WRITE OK', 10
user_test_message_end:
user_test_failure:
    db 'SYS_WRITE TEST FAILED', 10
user_test_failure_end:
user_test_blob_end:
