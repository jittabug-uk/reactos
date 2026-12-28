#ifndef NINJA_USB_H
#define NINJA_USB_H
#include <stdint.h>
/* Experimental EHCI high-speed BOT, direct or one hub tier, one read-only LUN. */
void usb_set_framebuffer(uint64_t,uint64_t);
int usb_scan(void);
uint64_t usb_sectors(void);
int usb_read(uint64_t,uint8_t[512]);
const char *usb_status(void);
unsigned usb_controller_count(void);
#endif
