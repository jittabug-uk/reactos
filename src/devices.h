#ifndef NINJA_DEVICES_H
#define NINJA_DEVICES_H
#include <stdint.h>
extern uintptr_t irq_stubs[16];
int legacy_devices_init(void);
uint64_t timer_ticks(void);
int keyboard_read(void); /* -1 when no key */
void hardware_irq(uint64_t irq);
#endif
