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
enum ar9287_radio_state { AR_RADIO_UNKNOWN, AR_RADIO_UNWIRED, AR_RADIO_OFF, AR_RADIO_ON };
struct ar9287_radio_status {
    enum ar9287_radio_state state;
    uint16_t config;
    uint8_t pin,active_low;
};
struct ar9287_rom {
    uint16_t words[AR9287_ROM_WORDS];
    uint16_t version,length,regulatory[2];
    uint8_t mac[6],rx_mask,tx_mask,revision,swapped;
    int valid,fault,master_disabled,awakened,rtc_sampled;
    uint32_t rtc_initial;
    unsigned wake_stage;
    struct ar9287_radio_status radio;
};
enum ar9287_gate { AR_GATE_OK, AR_GATE_PCI, AR_GATE_MASTER, AR_GATE_ASLEEP,
    AR_GATE_ACTIVE, AR_GATE_MAP, AR_GATE_ROM_BUSY, AR_GATE_ROM_INVALID,
    AR_GATE_TIMEOUT, AR_GATE_REBOOT, AR_GATE_PCIE, AR_GATE_DRAIN,
    AR_GATE_DMA_DISABLE, AR_GATE_WAKE_UNKNOWN, AR_GATE_WAKE_IRQ,
    AR_GATE_WAKE_FAILED };
/* Explicit ownership handoff: idle() verifies hardware state without
 * requiring BME=0. clear_master() must compare the live command and
 * change only BME, then verify readback. pending() returns -1 on error,
 * 0 for no pending PCIe transactions, 1 for pending. */
struct ar9287_handoff_io {
    void *ctx;
    enum ar9287_gate (*idle)(void *);
    int (*command)(void *,uint16_t *);
    int (*clear_master)(void *,uint16_t);
    int (*pending)(void *);
    int (*wait)(void *);
};
/* Power-on sequence for a known, unbound AR9287 only. safe() must
 * certify PCI ownership, BME=0, interrupts masked, stable BAR and SREV.
 * read/write are limited to the dedicated MAC/RTC reset registers. */
struct ar9287_wake_io {
    void *ctx;
    int (*safe)(void *);
    int (*read)(void *,unsigned,uint32_t *);
    int (*write)(void *,unsigned,uint32_t);
    int (*wait)(void *);
};
int ar9287_power_on(const struct ar9287_wake_io *,unsigned *stage);
int ar9287_rtc_known(uint32_t rtc);
enum ar9287_gate ar9287_idle_gate(uint32_t cmd,uint32_t rtc,uint32_t cr,
    uint32_t ier,uint32_t txe,uint32_t phy);
enum ar9287_gate ar9287_dma_handoff(const struct ar9287_handoff_io *,int *disabled);
enum ar9287_gate ar9287_rom_gate(uint32_t cmd,uint32_t rtc,uint32_t cr,
    uint32_t ier,uint32_t txe,uint32_t phy);
enum ar9287_gate ar9287_pci_rom(struct ar9287_rom *);
enum ar9287_radio_state ar9287_pci_radio_refresh(const struct ar9287_rom *,struct ar9287_radio_status *);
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

