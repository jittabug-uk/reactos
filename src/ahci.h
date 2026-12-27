#ifndef NINJA_AHCI_H
#define NINJA_AHCI_H
#include <stdint.h>
struct ahci_disk {
    unsigned pci_index,port;
    uint64_t sectors;
    int lba48;
    char model[41];
};
struct ahci_diag {
    const char *reason;
    unsigned pci_index,port;
    uint32_t tfd,is,ci,cmd;
};
void ahci_set_framebuffer(uint64_t base,uint64_t size);
unsigned ahci_probe(void);
const struct ahci_disk *ahci_get(unsigned index);
int ahci_read(const struct ahci_disk *disk,uint64_t lba,uint8_t data[512]);
const struct ahci_diag *ahci_diagnostic(void);
#endif
