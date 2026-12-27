#ifndef NINJA_PCI_H
#define NINJA_PCI_H
#include <stdint.h>
struct pci_device {
    uint16_t vendor, device_id, command;
    uint8_t bus, slot, function, class_code, subclass, interface, header;
    uint32_t bar5;
};
void pci_scan(void);
unsigned pci_total(void);
unsigned pci_count(void);
const struct pci_device *pci_get(unsigned index);
#endif
