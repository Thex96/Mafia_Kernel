#include <stdint.h>
#include <pit.h>

#define PIT_INPUT_HZ 1193182U
#define PIT_COMMAND 0x43
#define PIT_CHANNEL0 0x40

static volatile uint64_t ticks;

static inline void outb(uint16_t port, uint8_t value)
{
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static void pit_irq_tick(void)
{
    ++ticks;
}

/* Called only from the IRQ0 dispatch path. */
void pit_irq_handler(void)
{
    pit_irq_tick();
}

int pit_init(uint32_t frequency_hz)
{
    uint32_t divisor;
    if (frequency_hz == 0 || frequency_hz > PIT_INPUT_HZ)
        return 0;

    divisor = PIT_INPUT_HZ / frequency_hz;
    if (divisor == 0 || divisor > 0xffffU)
        return 0;

    ticks = 0;
    outb(PIT_COMMAND, 0x36);
    outb(PIT_CHANNEL0, (uint8_t)(divisor & 0xff));
    outb(PIT_CHANNEL0, (uint8_t)((divisor >> 8) & 0xff));
    return 1;
}

uint64_t pit_get_ticks(void)
{
    return ticks;
}

void pit_wait_ticks(uint64_t duration)
{
    uint64_t target = ticks + duration;

    while (ticks < target)
    {
        __asm__ volatile ("sti; hlt" ::: "memory");
    }
}
