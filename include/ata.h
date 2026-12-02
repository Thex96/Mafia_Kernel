#ifndef MAFIA_ATA_H
#define MAFIA_ATA_H

#include <stdint.h>

/* Primary-channel, master-device ATA PIO interface (28-bit LBA). */
int ata_init(void);
int ata_read_sector(uint32_t lba, void *buffer);
int ata_write_sector(uint32_t lba, const void *buffer);
uint32_t ata_sector_count(void);
int ata_self_test(void);

#endif
