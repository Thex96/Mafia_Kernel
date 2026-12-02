#include <stdint.h>
#include <stddef.h>
#include <task.h>
#include <gdt.h>
#include <syscall.h>
#include <process.h>
#include <vmm.h>
#include <serial.h>

#define SCHEDULER_QUANTUM_TICKS 5
#define KERNEL_CODE_SELECTOR 0x08
#define KERNEL_DATA_SELECTOR 0x10
#define USER_CODE_SELECTOR 0x23
#define USER_DATA_SELECTOR 0x1B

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

static void scheduler_halt(const char *message)
{
    if (message != NULL)
        serial_write(message);
    __asm__ volatile ("cli" ::: "memory");
    for (;;)
        __asm__ volatile ("hlt" ::: "memory");
}

static void clear_task(task_t *task)
{
    task->id = 0;
    task->state = TASK_UNUSED;
    task->frame = NULL;
    task->kernel_stack_top = 0;
    task->entry = NULL;
    task->argument = NULL;
    task->process = NULL;
    task->ticks = 0;
}

static void reap_zombie_tasks(void)
{
    for (size_t i = 1; i < TASK_MAX; ++i) {
        task_t *task = &tasks[i];
        if (task->state != TASK_ZOMBIE || task == current_task)
            continue;

        if (task->process != NULL) {
            /* Never destroy the address space currently loaded in CR3. */
            if (task->process->address_space.root_physical ==
                vmm_get_root_physical())
                continue;
            if (!process_destroy(task->process))
                continue;
        }
        clear_task(task);
    }
}

static void task_bootstrap(void)
{
    scheduler_run_current();
    task_exit();
}

int scheduler_init(void)
{
    if (initialized)
        return 0;

    for (size_t i = 0; i < TASK_MAX; ++i)
        clear_task(&tasks[i]);

    /* Slot zero represents the boot thread on the existing Limine stack. */
    tasks[0].id = 0;
    tasks[0].state = TASK_RUNNING;
    tasks[0].kernel_stack_top = gdt_get_kernel_stack();
    current_task = &tasks[0];
    scheduler_ticks = 0;
    context_switches = 0;

    /* Keep privilege-entry stacks synchronized with the boot task. */
    gdt_set_kernel_stack(current_task->kernel_stack_top);
    if (!syscall_set_kernel_stack(current_task->kernel_stack_top))
        return 0;

    initialized = 1;
    return 1;
}

static interrupt_frame_t *build_initial_frame(size_t slot,
                                               uint64_t rip,
                                               uint64_t cs,
                                               uint64_t rsp,
                                               uint64_t ss)
{
    uintptr_t stack_top = (uintptr_t)&task_stacks[slot][TASK_STACK_SIZE];
    interrupt_frame_t *frame;

    stack_top &= ~(uintptr_t)0xFULL;
    frame = (interrupt_frame_t *)(stack_top - sizeof(interrupt_frame_t));
    /* Same-CPL IRETQ consumes only RIP/CS/RFLAGS. Leave an 8-byte
       return slot so a kernel thread begins with SysV RSP == 8 mod 16. */
    if ((cs & 3ULL) == 0)
        frame = (interrupt_frame_t *)((uintptr_t)frame - sizeof(uint64_t));
    for (size_t j = 0; j < sizeof(*frame) / sizeof(uint64_t); ++j)
        ((uint64_t *)frame)[j] = 0;

    frame->vector = 0;
    frame->error_code = 0;
    frame->rip = rip;
    frame->cs = cs;
    frame->rflags = 0x202;
    frame->rsp = rsp;
    frame->ss = ss;
    return frame;
}

int task_create(task_entry_t entry, void *argument)
{
    if (!initialized || entry == NULL)
        return -1;

    for (size_t i = 1; i < TASK_MAX; ++i) {
        if (tasks[i].state != TASK_UNUSED)
            continue;

        uintptr_t stack_top = (uintptr_t)&task_stacks[i][TASK_STACK_SIZE];
        stack_top &= ~(uintptr_t)0xFULL;
        stack_top -= sizeof(uint64_t);
        *(uint64_t *)stack_top = 0;

        tasks[i].id = next_id++;
        tasks[i].state = TASK_READY;
        tasks[i].frame = build_initial_frame(
            i, (uint64_t)(uintptr_t)task_bootstrap,
            KERNEL_CODE_SELECTOR, stack_top, KERNEL_DATA_SELECTOR);
        tasks[i].kernel_stack_top =
            (uint64_t)(uintptr_t)&task_stacks[i][TASK_STACK_SIZE];
        tasks[i].entry = entry;
        tasks[i].argument = argument;
        tasks[i].process = NULL;
        tasks[i].ticks = 0;
        return (int)tasks[i].id;
    }

    return -1;
}

int task_create_process(struct process *process)
{
    if (!initialized || process == NULL ||
        process->state != PROCESS_READY ||
        process->address_space.root_physical == 0 ||
        process->entry_point == 0 ||
        process->stack_bottom >= process->stack_top ||
        process->user_stack_pointer < process->stack_bottom ||
        process->user_stack_pointer >= process->stack_top ||
        (process->user_stack_pointer & 0xFULL) != 8ULL)
        return -1;

    /* This initial process model deliberately permits one scheduled task per
       process. Shared-address-space threads need per-thread user stacks and
       coordinated process-wide teardown, which are a later extension. */
    for (size_t i = 1; i < TASK_MAX; ++i) {
        if (tasks[i].state != TASK_UNUSED && tasks[i].process == process)
            return -1;
    }

    for (size_t i = 1; i < TASK_MAX; ++i) {
        if (tasks[i].state != TASK_UNUSED)
            continue;

        tasks[i].id = next_id++;
        tasks[i].state = TASK_READY;
        tasks[i].frame = build_initial_frame(
            i, process->entry_point, USER_CODE_SELECTOR,
            process->user_stack_pointer, USER_DATA_SELECTOR);
        tasks[i].kernel_stack_top =
            (uint64_t)(uintptr_t)&task_stacks[i][TASK_STACK_SIZE];
        tasks[i].entry = NULL;
        tasks[i].argument = NULL;
        tasks[i].process = process;
        tasks[i].ticks = 0;
        process->state = PROCESS_READY;
        process->user_ticks = 0;
        return (int)tasks[i].id;
    }

    return -1;
}

static task_t *pick_next_task(void)
{
    size_t start = current_task ? (size_t)(current_task - tasks) : 0;

    for (size_t step = 1; step <= TASK_MAX; ++step) {
        size_t index = (start + step) % TASK_MAX;
        if ((tasks[index].state == TASK_READY ||
             tasks[index].state == TASK_RUNNING) &&
            tasks[index].frame != NULL &&
            tasks[index].kernel_stack_top != 0)
            return &tasks[index];
    }
    return NULL;
}

static void switch_to_task(task_t *next)
{
    vmm_address_space_t target;

    if (next->process != NULL) {
        target = next->process->address_space;
        if (target.root_physical == 0)
            scheduler_halt("FATAL: scheduled process has no address space.\n");
    } else {
        target.root_physical = vmm_get_kernel_root_physical();
    }

    if (!vmm_address_space_switch(&target))
        scheduler_halt("FATAL: address-space switch failed.\n");

    current_task = next;
    current_task->state = TASK_RUNNING;
    if (current_task->process != NULL)
        current_task->process->state = PROCESS_RUNNING;

    gdt_set_kernel_stack(current_task->kernel_stack_top);
    if (!syscall_set_kernel_stack(current_task->kernel_stack_top))
        scheduler_halt("FATAL: could not update syscall kernel stack.\n");
}

interrupt_frame_t *scheduler_on_user_exception(interrupt_frame_t *frame)
{
    task_t *faulted;
    task_t *next;

    if (!initialized || frame == NULL || (frame->cs & 3ULL) != 3ULL ||
        current_task == NULL || current_task->process == NULL ||
        current_task->state != TASK_RUNNING)
        return NULL;

    faulted = current_task;
    faulted->frame = frame;
    faulted->state = TASK_ZOMBIE;
    faulted->process->state = PROCESS_EXITING;

    /* Do not return to the faulting Ring 3 context. Select a different task,
       switch CR3 and privilege-entry stacks, then reclaim the process only
       after its address space is no longer active. */
    next = pick_next_task();
    if (next == NULL || next == faulted)
        scheduler_halt("FATAL: no task available after user-mode exception.\n");

    ++context_switches;
    switch_to_task(next);
    reap_zombie_tasks();
    return current_task->frame;
}

interrupt_frame_t *scheduler_on_timer(interrupt_frame_t *frame)
{
    task_t *previous;
    task_t *next;

    if (!initialized || frame == NULL)
        return frame;

    ++scheduler_ticks;
    previous = current_task;

    if (previous != NULL) {
        previous->frame = frame;
        ++previous->ticks;
        if (previous->process != NULL && (frame->cs & 3ULL) == 3ULL)
            ++previous->process->user_ticks;

        if (previous->state == TASK_RUNNING) {
            previous->state = TASK_READY;
            if (previous->process != NULL)
                previous->process->state = PROCESS_READY;
        }
    }

    if ((scheduler_ticks % SCHEDULER_QUANTUM_TICKS) != 0) {
        if (previous != NULL && previous->state != TASK_ZOMBIE) {
            previous->state = TASK_RUNNING;
            if (previous->process != NULL)
                previous->process->state = PROCESS_RUNNING;
        }
        return frame;
    }

    next = pick_next_task();
    if (next == NULL)
        scheduler_halt("FATAL: scheduler has no runnable task.\n");

    if (next != current_task) {
        ++context_switches;
        switch_to_task(next);
    } else {
        next->state = TASK_RUNNING;
        if (next->process != NULL)
            next->process->state = PROCESS_RUNNING;
    }

    /* We are now executing with a different task selected and its CR3 active. */
    reap_zombie_tasks();
    return current_task->frame;
}

void scheduler_run_current(void)
{
    task_entry_t entry;
    void *argument;

    if (current_task == NULL || current_task->id == 0 ||
        current_task->process != NULL)
        return;

    entry = current_task->entry;
    argument = current_task->argument;
    if (entry != NULL)
        entry(argument);
}

_Noreturn void task_exit(void)
{
    __asm__ volatile ("cli" ::: "memory");
    if (current_task != NULL)
        current_task->state = TASK_ZOMBIE;

    for (;;)
        __asm__ volatile ("sti; hlt" ::: "memory");
}

int task_exit_from_syscall(void)
{
    if (current_task == NULL || current_task->process == NULL)
        return 0;

    current_task->state = TASK_ZOMBIE;
    current_task->process->state = PROCESS_EXITING;
    /* SYSCALL entered with kernel GS active; restore the user GS base before
       idling so an interrupt-driven switch back to Ring 3 sees user GS=0. */
    __asm__ volatile ("swapgs" ::: "memory");
    for (;;)
        __asm__ volatile ("sti; hlt" ::: "memory");
}

int task_process_can_destroy(const struct process *process)
{
    if (process == NULL)
        return 0;

    for (size_t i = 0; i < TASK_MAX; ++i) {
        if (tasks[i].process == process &&
            tasks[i].state != TASK_UNUSED &&
            tasks[i].state != TASK_ZOMBIE)
            return 0;
    }
    return 1;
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
