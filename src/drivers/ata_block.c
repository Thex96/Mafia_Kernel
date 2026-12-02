#include <stddef.h>
#include <ata.h>
#include <block_device.h>

static block_device_t ata_device;

static int ata_block_read(uint64_t lba, void *buffer)
{
    if (lba > 0x0FFFFFFFULL) return 0;
    return ata_read_sector((uint32_t)lba, buffer);
}

static int ata_block_write(uint64_t lba, const void *buffer)
{
    if (lba > 0x0FFFFFFFULL) return 0;
    return ata_write_sector((uint32_t)lba, buffer);
}

int block_device_register_ata(void)
{
    uint32_t sectors = ata_sector_count();
    const block_device_t *current = block_device_default();

    if (current != NULL)
        return current == &ata_device;
    if (sectors == 0) return 0;

    ata_device.name = "ata-primary-master";
    ata_device.sector_count = sectors;
    ata_device.sector_size = BLOCK_DEVICE_SECTOR_SIZE;
    ata_device.read = ata_block_read;
    ata_device.write = ata_block_write;
    return block_device_register(&ata_device);
}
