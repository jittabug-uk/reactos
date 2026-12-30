#ifndef NINJA_DEVICES_H
#define NINJA_DEVICES_H
#include <stdint.h>
extern uintptr_t irq_stubs[16];
int legacy_devices_init(void);
uint64_t timer_ticks(void);
int keyboard_read(void); /* -1 when no key */
void keyboard_discard(void); /* clear queued bytes without controller access */
void hardware_irq(uint64_t irq);
struct mouse_event {int dx,dy;unsigned buttons;};
int mouse_start(void);
void mouse_stop(void);
int mouse_read(struct mouse_event *event);
#endif

