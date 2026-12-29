#ifndef NINJA_BCM57785_RESET_H
#define NINJA_BCM57785_RESET_H
#include "bcm57785-hw.h"
/* Host-independent reset transaction with a guarded PCI adapter.
 * prepared must certify exact PCIe BCM57785, D0, exclusive controller and
 * NVRAM ownership, no APE management, valid EEPROM, CPMU, masked IRQs,
 * DMA engines stopped, PCI master off and saved/configured PCI state.
 * restore must restore and verify PCI state, with master still OFF.
 * safe revalidates ownership, PCI and resource mapping throughout.
 * On failure, quarantine until a platform reset; never retry in place. */
struct bcm_reset_io {
    void *ctx;
    int (*read)(void *,enum bcm_space,unsigned,uint32_t *);
    int (*write)(void *,enum bcm_space,unsigned,uint32_t);
    void (*delay_us)(void *,unsigned);
    int (*prepared)(void *);
    int (*restore)(void *);
    int (*safe)(void *);
};
enum bcm_reset_state { BCM_RESET_NEW, BCM_RESET_READY, BCM_RESET_FAULT };
enum bcm_reset_phase { BCM_RESET_PREFLIGHT, BCM_RESET_NVRAM, BCM_RESET_FASTBOOT,
    BCM_RESET_MAILBOX, BCM_RESET_ARM, BCM_RESET_COMMAND, BCM_RESET_RESTORE,
    BCM_RESET_ARBITER, BCM_RESET_ENDIAN, BCM_RESET_HANDSHAKE, BCM_RESET_COMPLETE };
struct bcm_reset { enum bcm_reset_state state; enum bcm_reset_phase phase; };
const char *bcm_reset_phase_name(enum bcm_reset_phase);
int bcm57785_chip_id(uint32_t misc_ctl,uint32_t product_id,uint32_t *chip);
int bcm57785_reset(struct bcm_reset *,const struct bcm_reset_io *,uint32_t chip);
#endif

