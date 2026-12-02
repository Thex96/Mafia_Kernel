#ifndef MAFIA_PIC_H
#define MAFIA_PIC_H

#include <stdint.h>

void pic_init(void);
void pic_set_masks(uint8_t master_mask, uint8_t slave_mask);
void pic_send_eoi(uint8_t irq);

#endif
