#ifndef MAFIA_CONSOLE_H
#define MAFIA_CONSOLE_H

#include <stdint.h>

int console_init(void);
int console_is_available(void);
void console_clear(void);
void console_write_char(char c);
void console_write(const char *text);

#endif
