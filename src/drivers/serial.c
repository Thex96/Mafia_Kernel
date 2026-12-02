#include <serial.h>
#include <console.h>

#define COM1 0x3F8

static inline void outb(uint16_t port, uint8_t value)
{
    __asm__ volatile (
        "outb %0, %1"
        :
        : "a"(value), "Nd"(port)
    );
}

static inline uint8_t inb(uint16_t port)
{
    uint8_t value;

    __asm__ volatile (
        "inb %1, %0"
        : "=a"(value)
        : "Nd"(port)
    );

    return value;
}

void serial_init(void)
{
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x80);
    outb(COM1 + 0, 0x03);
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);
    outb(COM1 + 2, 0xC7);
    outb(COM1 + 4, 0x0B);
}

void serial_write_char(char c)
{
    /* Mirror kernel diagnostics to the framebuffer when it is available. */
    console_write_char(c);
    while ((inb(COM1 + 5) & 0x20) == 0)
    {
        __asm__ volatile ("pause");
    }

    outb(COM1, (uint8_t)c);
}

void serial_write(const char *str)
{
    while (*str)
    {
        if (*str == '\n')
        {
            serial_write_char('\r');
        }

        serial_write_char(*str);
        str++;
    }
}

void serial_write_hex(uint64_t value)
{
    static const char hex_digits[] = "0123456789ABCDEF";

    serial_write("0x");

    for (int i = 60; i >= 0; i -= 4)
    {
        uint8_t digit = (value >> i) & 0xF;
        serial_write_char(hex_digits[digit]);
    }
}
