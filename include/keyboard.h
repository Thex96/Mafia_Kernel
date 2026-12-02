#ifndef MAFIA_KEYBOARD_H
#define MAFIA_KEYBOARD_H

#include <stdint.h>

void keyboard_init(void);
void keyboard_irq_handler(void);
int keyboard_read_char(char *out);

#endif
