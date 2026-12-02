#include <stdint.h>
#include <stddef.h>
#include <ata.h>
#include <serial.h>

#define ATA_PRIMARY_IO       0x1F0
#define ATA_PRIMARY_CONTROL  0x3F6
#define ATA_REG_DATA         0
#define ATA_REG_ERROR        1
#define ATA_REG_FEATURES     1
#define ATA_REG_SECCOUNT0    2
#define ATA_REG_LBA0         3
#define ATA_REG_LBA1         4
#define ATA_REG_LBA2         5
#define ATA_REG_HDDEVSEL     6
#define ATA_REG_COMMAND      7
#define ATA_REG_STATUS       7

#define ATA_CMD_IDENTIFY     0xEC
#define ATA_CMD_READ_PIO     0x20
#define ATA_CMD_WRITE_PIO    0x30
#define ATA_CMD_CACHE_FLUSH  0xE7

#define ATA_SR_ERR           0x01
#define ATA_SR_DRQ           0x08
#define ATA_SR_DF            0x20
#define ATA_SR_BSY           0x80
#define ATA_LBA28_MAX        0x0FFFFFFFU
#define ATA_POLL_LIMIT       1000000U

static uint32_t ata_sectors;
static int ata_ready;

static inline void outb(uint16_t port, uint8_t value)
{
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint8_t inb(uint16_t port)
{
    uint8_t value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outw(uint16_t port, uint16_t value)
{
    __asm__ volatile ("outw %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint16_t inw(uint16_t port)
{
    uint16_t value;
    __asm__ volatile ("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static void ata_400ns_delay(void)
{
    (void)inb(ATA_PRIMARY_CONTROL);
    (void)inb(ATA_PRIMARY_CONTROL);
    (void)inb(ATA_PRIMARY_CONTROL);
    (void)inb(ATA_PRIMARY_CONTROL);
}

/* Wait for BSY to clear. A zero/0xFF status indicates no device. */
static int ata_wait_not_busy(uint8_t *final_status)
{
    for (uint32_t i = 0; i < ATA_POLL_LIMIT; ++i)
    {
        uint8_t status = inb(ATA_PRIMARY_IO + ATA_REG_STATUS);
        if (status == 0x00 || status == 0xFF)
            return 0;
        if ((status & ATA_SR_BSY) == 0)
        {
            if (final_status != NULL)
                *final_status = status;
            return 1;
        }
        __asm__ volatile ("pause");
    }
    return 0;
}

/* Wait until the device can transfer a data block. */
static int ata_wait_drq(void)
{
    uint8_t status;
    if (!ata_wait_not_busy(&status))
        return 0;

    for (uint32_t i = 0; i < ATA_POLL_LIMIT; ++i)
    {
        if (status & (ATA_SR_ERR | ATA_SR_DF))
            return 0;
        if (status & ATA_SR_DRQ)
            return 1;
        status = inb(ATA_PRIMARY_IO + ATA_REG_STATUS);
        if (status == 0x00 || status == 0xFF)
            return 0;
        if (status & ATA_SR_BSY)
        {
            if (!ata_wait_not_busy(&status))
                return 0;
        }
        __asm__ volatile ("pause");
    }
    return 0;
}

static void ata_select_lba(uint32_t lba)
{
    outb(ATA_PRIMARY_IO + ATA_REG_HDDEVSEL,
         (uint8_t)(0xE0U | ((lba >> 24) & 0x0FU)));
    ata_400ns_delay();
    outb(ATA_PRIMARY_IO + ATA_REG_FEATURES, 0);
    outb(ATA_PRIMARY_IO + ATA_REG_SECCOUNT0, 1);
    outb(ATA_PRIMARY_IO + ATA_REG_LBA0, (uint8_t)lba);
    outb(ATA_PRIMARY_IO + ATA_REG_LBA1, (uint8_t)(lba >> 8));
    outb(ATA_PRIMARY_IO + ATA_REG_LBA2, (uint8_t)(lba >> 16));
}

int ata_init(void)
{
    uint16_t identify[256];
    uint8_t status;

    ata_ready = 0;
    ata_sectors = 0;

    /* Disable device interrupts: this driver deliberately uses polling. */
    outb(ATA_PRIMARY_CONTROL, 0x02);
    outb(ATA_PRIMARY_IO + ATA_REG_HDDEVSEL, 0xA0); /* Primary master. */
    ata_400ns_delay();
    outb(ATA_PRIMARY_IO + ATA_REG_SECCOUNT0, 0);
    outb(ATA_PRIMARY_IO + ATA_REG_LBA0, 0);
    outb(ATA_PRIMARY_IO + ATA_REG_LBA1, 0);
    outb(ATA_PRIMARY_IO + ATA_REG_LBA2, 0);
    outb(ATA_PRIMARY_IO + ATA_REG_COMMAND, ATA_CMD_IDENTIFY);

    status = inb(ATA_PRIMARY_IO + ATA_REG_STATUS);
    if (status == 0x00 || status == 0xFF)
        return 0;
    if (!ata_wait_not_busy(&status))
        return 0;

    /* Nonzero LBA mid/high after IDENTIFY indicates a non-ATA device. */
    if (inb(ATA_PRIMARY_IO + ATA_REG_LBA1) != 0 ||
        inb(ATA_PRIMARY_IO + ATA_REG_LBA2) != 0)
        return 0;

    if (!ata_wait_drq())
        return 0;

    for (size_t i = 0; i < 256; ++i)
        identify[i] = inw(ATA_PRIMARY_IO + ATA_REG_DATA);

    if ((identify[49] & (1U << 9)) == 0)
        return 0; /* LBA capability is required. */

    ata_sectors = ((uint32_t)identify[61] << 16) | identify[60];
    if (ata_sectors == 0)
        return 0;
    if (ata_sectors > ATA_LBA28_MAX + 1U)
        ata_sectors = ATA_LBA28_MAX + 1U;

    ata_ready = 1;
    return 1;
}

int ata_read_sector(uint32_t lba, void *buffer)
{
    uint16_t *words = (uint16_t *)buffer;
    if (!ata_ready || buffer == NULL || lba >= ata_sectors || lba > ATA_LBA28_MAX)
        return 0;

    ata_select_lba(lba);
    outb(ATA_PRIMARY_IO + ATA_REG_COMMAND, ATA_CMD_READ_PIO);
    if (!ata_wait_drq())
        return 0;

    for (size_t i = 0; i < 256; ++i)
        words[i] = inw(ATA_PRIMARY_IO + ATA_REG_DATA);

    return ata_wait_not_busy(NULL);
}

int ata_write_sector(uint32_t lba, const void *buffer)
{
    const uint16_t *words = (const uint16_t *)buffer;
    if (!ata_ready || buffer == NULL || lba >= ata_sectors || lba > ATA_LBA28_MAX)
        return 0;

    ata_select_lba(lba);
    outb(ATA_PRIMARY_IO + ATA_REG_COMMAND, ATA_CMD_WRITE_PIO);
    if (!ata_wait_drq())
        return 0;

    for (size_t i = 0; i < 256; ++i)
        outw(ATA_PRIMARY_IO + ATA_REG_DATA, words[i]);

    ata_400ns_delay();
    if (!ata_wait_not_busy(NULL))
        return 0;

    outb(ATA_PRIMARY_IO + ATA_REG_COMMAND, ATA_CMD_CACHE_FLUSH);
    return ata_wait_not_busy(NULL);
}

uint32_t ata_sector_count(void)
{
    return ata_sectors;
}

int ata_self_test(void)
{
    uint16_t write_buffer[256];
    uint16_t read_buffer[256];

    if (!ata_ready || ata_sectors < 2)
        return 0;

    /* The QEMU run target attaches a disposable build/ata-test.img. */
    for (size_t i = 0; i < 256; ++i)
        write_buffer[i] = (uint16_t)(0xA500U ^ (uint16_t)(i * 37U));

    if (!ata_write_sector(1, write_buffer) ||
        !ata_read_sector(1, read_buffer))
        return 0;

    for (size_t i = 0; i < 256; ++i)
    {
        if (read_buffer[i] != write_buffer[i])
            return 0;
    }
    return 1;
}
