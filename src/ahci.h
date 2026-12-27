#ifndef NINJA_AHCI_H
#define NINJA_AHCI_H
#include <stdint.h>
struct ahci_disk {
    unsigned pci_index,port;
    uint64_t sectors;
    int lba48,flush_ext;
    uint8_t serial[20];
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
#define AHCI_MAX_SECTORS 128
int ahci_read_many(const struct ahci_disk *disk,uint64_t lba,unsigned n,uint8_t *data);
int ahci_write_many(const struct ahci_disk *disk,uint64_t lba,unsigned n,const uint8_t *data);
int ahci_flush(const struct ahci_disk *disk);
const struct ahci_diag *ahci_diagnostic(void);
#endif
