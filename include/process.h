#ifndef MAFIA_PROCESS_H
#define MAFIA_PROCESS_H

#include <stdint.h>
#include <stddef.h>
#include <vmm.h>
#include <elf64.h>

#define PROCESS_USER_STACK_PAGES 8U

typedef enum {
    PROCESS_EMPTY = 0,
    PROCESS_READY,
    PROCESS_RUNNING,
    PROCESS_EXITING,
    PROCESS_TERMINATED
} process_state_t;

typedef struct process {
    uint64_t pid;
    process_state_t state;
    vmm_address_space_t address_space;
    uint64_t entry_point;
    uint64_t user_stack_pointer;
    elf64_image_info_t image;
    uint64_t stack_bottom;
    uint64_t stack_top;
    uint64_t user_ticks;
} process_t;

/*
 * The process object must be zero-initialized before first use.
 * Creates an isolated address space, loads a static x86-64 ELF executable,
 * and maps an initial user stack. The current scheduler associates one user
 * task with each process; shared-address-space user threads are not supported.
 * A process attached to a live task cannot be destroyed directly. SYS_EXIT
 * marks it exiting and the scheduler reclaims it after switching away.
 */
int process_create_elf(process_t *process, const void *image, size_t image_size);
int process_destroy(process_t *process);

#endif
