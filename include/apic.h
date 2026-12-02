#ifndef MAFIA_APIC_H
#define MAFIA_APIC_H

/* Route legacy 8259 PIC interrupts through the local APIC LINT0 pin. */
int apic_enable_legacy_pic(void);

#endif
