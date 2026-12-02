#ifndef MAFIA_TASK_H
#define MAFIA_TASK_H

#include <stdint.h>
#include <idt.h>

#define TASK_MAX 8
#define TASK_STACK_SIZE 16384

typedef enum {
    TASK_UNUSED = 0,
    TASK_READY,
    TASK_RUNNING,
    TASK_ZOMBIE
} task_state_t;

typedef void (*task_entry_t)(void *argument);

struct process;

typedef struct {
    uint64_t id;
    task_state_t state;
    interrupt_frame_t *frame;
    uint64_t kernel_stack_top;
    task_entry_t entry;
    void *argument;
    struct process *process;
    uint64_t ticks;
} task_t;

int scheduler_init(void);
int task_create(task_entry_t entry, void *argument);
int task_create_process(struct process *process);
/* True only when no live task still owns or can execute this process. */
int task_process_can_destroy(const struct process *process);
uint64_t scheduler_get_ticks(void);
uint64_t scheduler_get_switches(void);
uint32_t scheduler_get_current_id(void);
interrupt_frame_t *scheduler_on_timer(interrupt_frame_t *frame);
interrupt_frame_t *scheduler_on_user_exception(interrupt_frame_t *frame);
void scheduler_run_current(void);
_Noreturn void task_exit(void);
int task_exit_from_syscall(void);

#endif
