#ifndef NINJA_AR9287_EEPROM_H
#define NINJA_AR9287_EEPROM_H
#include <stdint.h>
/* OpenBSD packed EEPROM layout is 727 bytes; ar5008 reads 363 complete
 * words. Do not use calibration data until a full RF driver validates it. */
#define AR9287_ROM_WORDS 363u
struct ar9287_rom_io {
    void *ctx;
    int (*read)(void *,unsigned,uint32_t *);
    void (*delay_us)(void *,unsigned);
    /* Certify exclusive ownership, awake, correct BAR and IRQ/DMA/RF off.
     * Reads of the EEPROM aperture initiate an internal read transaction. */
    int (*safe)(void *);
};
struct ar9287_rom {
    uint16_t words[AR9287_ROM_WORDS];
    uint16_t version,length,regulatory[2];
    uint8_t mac[6],rx_mask,tx_mask,revision,swapped;
    int valid,fault;
};
enum ar9287_gate { AR_GATE_OK, AR_GATE_PCI, AR_GATE_MASTER, AR_GATE_ASLEEP,
    AR_GATE_ACTIVE, AR_GATE_MAP, AR_GATE_ROM_BUSY, AR_GATE_ROM_INVALID,
    AR_GATE_TIMEOUT, AR_GATE_REBOOT };
enum ar9287_gate ar9287_rom_gate(uint32_t cmd,uint32_t rtc,uint32_t cr,
    uint32_t ier,uint32_t txe,uint32_t phy);
enum ar9287_gate ar9287_pci_rom(struct ar9287_rom *);
int ar9287_revision(uint32_t srev,uint8_t *rev);
int ar9287_read_rom(struct ar9287_rom *,const struct ar9287_rom_io *,uint32_t pci_id);
struct ar9287_probe {
    uint64_t bar;
    uint32_t srev,subsystem;
    uint8_t revision;
    int known;
};
int ar9287_pci_probe(struct ar9287_probe *);
#endif
