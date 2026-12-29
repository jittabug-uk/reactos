#ifndef NINJA_PCI_H
#define NINJA_PCI_H
#include <stdint.h>
#include "bcm57785-hw.h"
struct pci_device {
    uint16_t vendor, device_id, command;
    uint8_t bus, slot, function, class_code, subclass, interface, header;
    uint32_t bar0,bar5;
};
void pci_scan(void);
unsigned pci_total(void);
unsigned pci_count(void);
const struct pci_device *pci_get(unsigned index);
/* Used only by the explicitly requested EHCI ownership handoff. */
uint32_t pci_usb_read(unsigned,unsigned);
int pci_usb_write(unsigned,unsigned,uint32_t);
int pci_usb_enable_master(unsigned);
int pci_rtl8139_master(unsigned index,int enable);
enum bcm_dma_stage { BCM_DMA_LINK_REQUIRED, BCM_DMA_ISOLATION, BCM_DMA_QUEUE_BUSY,
    BCM_DMA_NO_MEMORY, BCM_DMA_REBOOT, BCM_DMA_PREPARED };
struct bcm_dma_result { enum bcm_dma_stage stage; uint32_t reg,observed,pages,mbps; int link_up; uint64_t base; };
int bcm_pci_dma_prepare(struct bcm_dma_result *);
struct network_link;
enum bcm_net_stage { BCM_NET_NO_LINK, BCM_NET_ISOLATION, BCM_NET_RESET, BCM_NET_LINK,
    BCM_NET_MEMORY, BCM_NET_ENGINES, BCM_NET_OPEN, BCM_NET_REBOOT };
struct bcm_net_result { enum bcm_net_stage stage; uint32_t reg,observed,mbps,tx,tx_done,rx; int isolated; const char *reset_phase,*dma_phase;
    uint32_t rx_posted,rx_hw,ret_hw,rx_good,rx_drop,tx_packets,tx_completed;
    int ring_fault,reconnect_allowed;struct bcm_mac_counters mac; };
int bcm_pci_net_open(struct network_link *,struct bcm_net_result *);
int bcm_pci_net_close(struct bcm_net_result *,int explicit_disconnect);
int bcm_pci_net_service(void);
int bcm_pci_net_snapshot(struct bcm_net_result *);
int bcm_pci_net_emergency_isolate(void);
#endif

