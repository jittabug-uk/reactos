#ifndef NINJA_RTL8139_H
#define NINJA_RTL8139_H
#include "network.h"
#define RTL_RX_BYTES 8192u
#define RTL_RX_STORAGE (RTL_RX_BYTES+2048u)
#define RTL_TX_STORAGE 1536u
/* Polling legacy-mode RTL8139 transport. No NDIS or interrupt dependency.
 * The platform supplies validated I/O access and permanently reserved low
 * DMA memory; no activation or release of PCI bus master in the core. */
struct rtl_io {
    void *ctx;
    uint32_t (*read)(void *, unsigned reg, unsigned width);
    void (*write)(void *, unsigned reg, unsigned width, uint32_t value);
    uint32_t (*now_ms)(void *);
};
struct rtl8139 {
    struct rtl_io io;
    volatile uint8_t *rx, *tx;
    uint32_t rx_phys, tx_phys;
    unsigned cursor, slot;
    int running, fault;
};
int rtl8139_start(struct rtl8139 *, const struct rtl_io *,
                  volatile uint8_t *rx, uint32_t rx_phys,
                  volatile uint8_t *tx, uint32_t tx_phys, struct network_link *);
int rtl8139_stop(struct rtl8139 *);
/* Only called from the explicitly gated QEMU test shell. */
int rtl8139_pci_open(struct network_link *);
int rtl8139_pci_close(void);
const char *rtl8139_pci_status(void);
#endif
