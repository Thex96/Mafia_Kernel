#ifndef MAFIA_PIT_H
#define MAFIA_PIT_H

#include <stdint.h>

int pit_init(uint32_t frequency_hz);
uint64_t pit_get_ticks(void);
void pit_wait_ticks(uint64_t ticks);

#endif
