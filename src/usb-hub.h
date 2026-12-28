#ifndef NINJA_USB_HUB_H
#define NINJA_USB_HUB_H
#include <stdint.h>
/* One high-speed USB 2.0 hub. All transfers are serialized on behalf of
 * the already configured hub; probe must enumerate only an HS child. */
struct usb_hub_ops {
    int (*control)(void *, unsigned, unsigned, unsigned, unsigned,
                   unsigned, uint8_t *, unsigned *);
    int (*delay)(void *, unsigned); /* 100 Hz ticks */
    int (*probe)(void *, unsigned); /* unique child address; -1 fatal */
    void *ctx;
};
unsigned usb_hub_find(const struct usb_hub_ops *);
int usb_hub_port_live(const struct usb_hub_ops *, unsigned);
#endif
