#ifndef NINJA_ATA_H
#define NINJA_ATA_H
#include <stdint.h>
struct ata_disk {
    uint16_t io,control;
    uint8_t drive;
    uint64_t sectors;
    char model[41];
};
unsigned ata_probe(void);
const struct ata_disk *ata_get(unsigned index);
/* Read LBA 0 on the previously identified disk; caller supplies 512 bytes. */
int ata_read(const struct ata_disk *disk,uint64_t lba,uint8_t sector[512]);
int ata_read0(const struct ata_disk *disk,uint8_t sector[512]);
#endif
