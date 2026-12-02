#include <stdint.h>
#include <stddef.h>
#include <task.h>

#define SCHEDULER_QUANTUM_TICKS 5
#define KERNEL_CODE_SELECTOR 0x08
#define KERNEL_DATA_SELECTOR 0x10

_Static_assert(sizeof(interrupt_frame_t) == 176,
               "Unexpected 64-bit interrupt frame layout");
_Static_assert(offsetof(interrupt_frame_t, rip) == 136,
               "Unexpected interrupt RIP offset");
_Static_assert(offsetof(interrupt_frame_t, rsp) == 160,
               "Unexpected interrupt RSP offset");
_Static_assert(offsetof(interrupt_frame_t, ss) == 168,
               "Unexpected interrupt SS offset");

static task_t tasks[TASK_MAX];
static uint8_t task_stacks[TASK_MAX][TASK_STACK_SIZE] __attribute__((aligned(16)));
static task_t *current_task;
static uint64_t next_id = 1;
static uint64_t scheduler_ticks;
static uint64_t context_switches;
static int initialized;

static void task_bootstrap(void)
{
    scheduler_run_current();
    task_exit();
}

int scheduler_init(void)
{
    if (initialized)
        return 0;

    for (size_t i = 0; i < TASK_MAX; ++i) {
        tasks[i].id = 0;
        tasks[i].state = TASK_UNUSED;
        tasks[i].frame = NULL;
        tasks[i].entry = NULL;
        tasks[i].argument = NULL;
        tasks[i].ticks = 0;
    }

    /* Slot zero represents the boot thread on the existing Limine stack. */
    tasks[0].id = 0;
    tasks[0].state = TASK_RUNNING;
    current_task = &tasks[0];
    scheduler_ticks = 0;
    context_switches = 0;
    initialized = 1;
    return 1;
}

int task_create(task_entry_t entry, void *argument)
{
    if (!initialized || entry == NULL)
        return -1;

    for (size_t i = 1; i < TASK_MAX; ++i) {
        if (tasks[i].state != TASK_UNUSED)
            continue;

        /*
         * In 64-bit mode, IRETQ always restores SS:RSP as well as
         * RFLAGS:CS:RIP.  Build the complete five-qword CPU return frame.
         * The restored RSP is 8 mod 16, as required at SysV function entry.
         */
        uintptr_t stack_top = (uintptr_t)&task_stacks[i][TASK_STACK_SIZE];
        stack_top &= ~(uintptr_t)0xFULL;
        stack_top -= sizeof(uint64_t);
        *(uint64_t *)stack_top = 0; /* Defensive return address if bootstrap returns. */

        interrupt_frame_t *frame =
            (interrupt_frame_t *)(stack_top - sizeof(interrupt_frame_t));

        for (size_t j = 0; j < sizeof(*frame) / sizeof(uint64_t); ++j)
            ((uint64_t *)frame)[j] = 0;

        frame->vector = 0;
        frame->error_code = 0;
        frame->rip = (uint64_t)(uintptr_t)task_bootstrap;
        frame->cs = KERNEL_CODE_SELECTOR;
        frame->rflags = 0x202;
        frame->rsp = stack_top;
        frame->ss = KERNEL_DATA_SELECTOR;

        tasks[i].id = next_id++;
        tasks[i].state = TASK_READY;
        tasks[i].frame = frame;
        tasks[i].entry = entry;
        tasks[i].argument = argument;
        tasks[i].ticks = 0;

        return (int)tasks[i].id;
    }

    return -1;
}

static task_t *pick_next_task(void)
{
    size_t start = current_task ? (size_t)(current_task - tasks) : 0;

    for (size_t step = 1; step <= TASK_MAX; ++step) {
        size_t index = (start + step) % TASK_MAX;
        if (tasks[index].state == TASK_READY ||
            tasks[index].state == TASK_RUNNING)
            return &tasks[index];
    }

    return &tasks[0];
}

interrupt_frame_t *scheduler_on_timer(interrupt_frame_t *frame)
{
    task_t *next;

    if (!initialized || frame == NULL)
        return frame;

    ++scheduler_ticks;

    if (current_task != NULL) {
        current_task->frame = frame;
        ++current_task->ticks;
        if (current_task->state == TASK_RUNNING)
            current_task->state = TASK_READY;
    }

    if ((scheduler_ticks % SCHEDULER_QUANTUM_TICKS) != 0)
        return frame;

    next = pick_next_task();
    if (next == NULL || next->frame == NULL) {
        if (current_task != NULL)
            current_task->state = TASK_RUNNING;
        return frame;
    }

    if (next != current_task) {
        ++context_switches;
        current_task = next;
    }

    current_task->state = TASK_RUNNING;
    return current_task->frame;
}

void scheduler_run_current(void)
{
    task_entry_t entry;
    void *argument;

    if (current_task == NULL || current_task->id == 0)
        return;

    entry = current_task->entry;
    argument = current_task->argument;
    if (entry != NULL)
        entry(argument);
}

_Noreturn void task_exit(void)
{
    __asm__ volatile ("cli");
    if (current_task != NULL)
        current_task->state = TASK_ZOMBIE;

    for (;;)
        __asm__ volatile ("sti; hlt" ::: "memory");
}

uint64_t scheduler_get_ticks(void)
{
    return scheduler_ticks;
}

uint64_t scheduler_get_switches(void)
{
    return context_switches;
}

uint32_t scheduler_get_current_id(void)
{
    return current_task ? (uint32_t)current_task->id : 0;
}
