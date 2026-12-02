#include <stdint.h>
#include <keyboard.h>

#define KEYBOARD_DATA_PORT 0x60
#define KEYBOARD_STATUS_PORT 0x64
#define KEYBOARD_BUFFER_SIZE 128

static volatile char buffer[KEYBOARD_BUFFER_SIZE];
static volatile uint16_t head;
static volatile uint16_t tail;
static int shift_down;
static int caps_lock;

static inline uint8_t inb(uint16_t port)
{
    uint8_t value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outb(uint16_t port, uint8_t value)
{
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static const char keymap[128] = {
    [0x02]='1',[0x03]='2',[0x04]='3',[0x05]='4',[0x06]='5',
    [0x07]='6',[0x08]='7',[0x09]='8',[0x0A]='9',[0x0B]='0',
    [0x0C]='-',[0x0D]='=',[0x0E]='\b',[0x0F]='\t',
    [0x10]='q',[0x11]='w',[0x12]='e',[0x13]='r',[0x14]='t',
    [0x15]='y',[0x16]='u',[0x17]='i',[0x18]='o',[0x19]='p',
    [0x1A]='[',[0x1B]=']',[0x1C]='\n',
    [0x1E]='a',[0x1F]='s',[0x20]='d',[0x21]='f',[0x22]='g',
    [0x23]='h',[0x24]='j',[0x25]='k',[0x26]='l',
    [0x27]=';',[0x28]='\'',[0x29]='`',[0x2B]='\\',
    [0x2C]='z',[0x2D]='x',[0x2E]='c',[0x2F]='v',[0x30]='b',
    [0x31]='n',[0x32]='m',[0x33]=',',[0x34]='.',[0x35]='/',
    [0x39]=' '
};

static char shifted(char c)
{
    if (c >= 'a' && c <= 'z')
        return (char)(c - 'a' + 'A');
    switch (c) {
        case '1': return '!'; case '2': return '@'; case '3': return '#';
        case '4': return '$'; case '5': return '%'; case '6': return '^';
        case '7': return '&'; case '8': return '*'; case '9': return '(';
        case '0': return ')'; case '-': return '_'; case '=': return '+';
        case '[': return '{'; case ']': return '}'; case ';': return ':';
        case '\'': return '"'; case '`': return '~'; case '\\': return '|';
        case ',': return '<'; case '.': return '>'; case '/': return '?';
        default: return c;
    }
}

void keyboard_init(void)
{
    head = tail = 0;
    shift_down = 0;
    caps_lock = 0;

    /* Enable the first PS/2 port; leave controller translation at firmware default. */
    for (uint32_t spin = 0; spin < 100000U; ++spin) {
        if ((inb(KEYBOARD_STATUS_PORT) & 0x02) == 0)
            break;
    }
    outb(KEYBOARD_STATUS_PORT, 0xAE);
}

void keyboard_irq_handler(void)
{
    uint8_t scan = inb(KEYBOARD_DATA_PORT);
    uint8_t code = scan & 0x7f;
    int released = (scan & 0x80) != 0;

    if (code == 0x2A || code == 0x36) {
        shift_down = !released;
        return;
    }
    if (released)
        return;
    if (code == 0x3A) {
        caps_lock = !caps_lock;
        return;
    }

    char c = keymap[code];
    if (c >= 'a' && c <= 'z') {
        if (shift_down ^ caps_lock)
            c = shifted(c);
    } else if (shift_down) {
        c = shifted(c);
    }

    if (c == 0)
        return;

    uint16_t next = (uint16_t)((head + 1) % KEYBOARD_BUFFER_SIZE);
    if (next != tail) {
        buffer[head] = c;
        head = next;
    }
}

int keyboard_read_char(char *out)
{
    if (out == 0 || tail == head)
        return 0;
    *out = buffer[tail];
    tail = (uint16_t)((tail + 1) % KEYBOARD_BUFFER_SIZE);
    return 1;
}
