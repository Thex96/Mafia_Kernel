#ifndef MAFIA_FAT16_H
#define MAFIA_FAT16_H
#include <stdint.h>
#include <stddef.h>
int fat16_format(void);
int fat16_mount(void);
int fat16_create(const char *path);
int fat16_mkdir(const char *path);
int fat16_write(const char *path, const void *data, uint32_t size);
int fat16_read(const char *path, void *buffer, uint32_t capacity, uint32_t *bytes_read);
int fat16_exists(const char *path);
int fat16_remove(const char *path);
int fat16_list(const char *path, char *buffer, uint32_t capacity, uint32_t *bytes_written);
int fat16_file_size(const char *path, uint32_t *size);
#endif
