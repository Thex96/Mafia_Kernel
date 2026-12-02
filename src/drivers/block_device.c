#include <stddef.h>
#include <block_device.h>

static const block_device_t *default_device;

int block_device_register(const block_device_t *device)
{
    if (device == NULL || device->name == NULL ||
        device->sector_count == 0 ||
        device->sector_size != BLOCK_DEVICE_SECTOR_SIZE ||
        device->read == NULL || device->write == NULL)
        return 0;

    if (default_device != NULL)
        return default_device == device;

    default_device = device;
    return 1;
}

const block_device_t *block_device_default(void)
{
    return default_device;
}

uint64_t block_device_sector_count(void)
{
    return default_device != NULL ? default_device->sector_count : 0;
}

int block_device_read(uint64_t lba, void *buffer)
{
    if (default_device == NULL || buffer == NULL ||
        lba >= default_device->sector_count)
        return 0;
    return default_device->read(lba, buffer);
}

int block_device_write(uint64_t lba, const void *buffer)
{
    if (default_device == NULL || buffer == NULL ||
        lba >= default_device->sector_count)
        return 0;
    return default_device->write(lba, buffer);
}
