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

typedef struct {
    uint64_t id;
    task_state_t state;
    interrupt_frame_t *frame;
    task_entry_t entry;
    void *argument;
    uint64_t ticks;
} task_t;

int scheduler_init(void);
int task_create(task_entry_t entry, void *argument);
uint64_t scheduler_get_ticks(void);
uint64_t scheduler_get_switches(void);
uint32_t scheduler_get_current_id(void);
interrupt_frame_t *scheduler_on_timer(interrupt_frame_t *frame);
void scheduler_run_current(void);
_Noreturn void task_exit(void);

#endif
