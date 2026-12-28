#ifndef NINJA_PCI_H
#define NINJA_PCI_H
#include <stdint.h>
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
#endif
