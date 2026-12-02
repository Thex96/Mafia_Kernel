#ifndef MAFIA_FAT16_H
#define MAFIA_FAT16_H
#include <stdint.h>
#include <stddef.h>
int fat16_format(void);
int fat16_mount(void);
int fat16_create(const char *name);
int fat16_write(const char *name, const void *data, uint32_t size);
int fat16_read(const char *name, void *buffer, uint32_t capacity, uint32_t *bytes_read);
int fat16_exists(const char *name);
#endif
