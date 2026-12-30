#ifndef NINJA_DEVICES_H
#define NINJA_DEVICES_H
#include <stdint.h>
extern uintptr_t irq_stubs[16];
int legacy_devices_init(void);
uint64_t timer_ticks(void);
enum keyboard_layout { KEYBOARD_UK, KEYBOARD_US };
struct keyboard_decoder { uint8_t shifts,caps,extended,pause_bytes; };
int keyboard_decode(struct keyboard_decoder *,enum keyboard_layout,uint8_t);
void keyboard_set_layout(enum keyboard_layout);
enum keyboard_layout keyboard_get_layout(void);
int keyboard_read(void); /* -1 when no key */
void keyboard_discard(void); /* clear queued bytes without controller access */
void hardware_irq(uint64_t irq);
struct mouse_event {int dx,dy;unsigned buttons;};
int mouse_start(void);
void mouse_stop(void);
int mouse_read(struct mouse_event *event);
#endif

