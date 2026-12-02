#ifndef MAFIA_BLOCK_DEVICE_H
#define MAFIA_BLOCK_DEVICE_H

#include <stdint.h>

#define BLOCK_DEVICE_SECTOR_SIZE 512U

typedef int (*block_device_read_fn)(uint64_t lba, void *buffer);
typedef int (*block_device_write_fn)(uint64_t lba, const void *buffer);

typedef struct {
    const char *name;
    uint64_t sector_count;
    uint32_t sector_size;
    block_device_read_fn read;
    block_device_write_fn write;
} block_device_t;

/* Current implementation supports one registered default device. */
int block_device_register(const block_device_t *device);
const block_device_t *block_device_default(void);
uint64_t block_device_sector_count(void);
int block_device_read(uint64_t lba, void *buffer);
int block_device_write(uint64_t lba, const void *buffer);

/* Registers the existing primary-master ATA PIO device if available. */
int block_device_register_ata(void);

#endif
