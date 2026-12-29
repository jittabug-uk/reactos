#ifndef NINJA_BCM57785_CONTROL_H
#define NINJA_BCM57785_CONTROL_H
#include <stdint.h>

/* Dedicated management interface: caller must already own the MAC and have
 * initialized its clocks/MMIO. Callbacks are serialized; writes must be
 * flushed by a subsequent register read. No DMA or PCI writes here. */
struct bcm_control {
    void *ctx;
    int (*read)(void *,unsigned,uint32_t *);
    int (*write)(void *,unsigned,uint32_t);
    void (*delay_us)(void *,unsigned);
    int fault; /* timeout/I/O uncertainty: no more commands until device reset */
};
#define BCM_MI_COMM 0x44cu
#define BCM_MI_MODE 0x454u
#define BCM_MI_POLL 0x10u
#define BCM_MI_BUSY 0x20000000u
#define BCM_MI_FAILED 0x10000000u
int bcm_phy_read(struct bcm_control *,unsigned,uint16_t *);
int bcm_phy_write(struct bcm_control *,unsigned,uint16_t);
struct bcm_phy_link {
    uint32_t id;
    unsigned mbps;
    int full_duplex, link_up, resolved;
};
/* Read a stable Clause 22 link advertisement, including latch-low status.
 * A successful read need not mean link is up or negotiation resolved. */
int bcm_phy_link_read(struct bcm_control *,struct bcm_phy_link *);
/* Bounded read-only negotiation continuation. Never restart or reset PHY. */
int bcm_phy_wait_link(struct bcm_control *,uint32_t expected_id,unsigned samples,struct bcm_phy_link *);

/* Passive probe only: no management transactions or hardware writes. */
enum bcm_probe_status { BCM_NOT_FOUND, BCM_CONFIG_CHANGED, BCM_DECODE_OFF,
    BCM_BAR_INVALID, BCM_NOT_D0, BCM_MAP_REFUSED, BCM_REG_REFUSED, BCM_PROBE_OK };
struct bcm_probe {
    uint8_t mac[6], revision;
    uint32_t mi_mode, mi_status, tx_status, subsystem, asic_raw, asic_id;
    uint64_t bar;
    uint32_t pci_command, bar0, bar1, bar2, bar3, pci_class;
    enum bcm_probe_status status;
    int mac_valid, asic_known;
};
int bcm_probe_decode(uint32_t command,uint32_t bar0,uint32_t bar1,uint64_t *);
int bcm_probe_read(struct bcm_control *,struct bcm_probe *);
int bcm_pci_probe(struct bcm_probe *);
/* Explicit link-only diagnostic; no MAC/DMA engines are enabled. */
enum bcm_link_stage { BCM_LINK_REFUSED, BCM_LINK_ISOLATION, BCM_LINK_MDIO,
    BCM_LINK_PHY_ID, BCM_LINK_RESET, BCM_LINK_ADVERTISE, BCM_LINK_WAIT,
    BCM_LINK_UP, BCM_LINK_DOWN, BCM_LINK_REBOOT, BCM_LINK_ID_CHANGED,
    BCM_LINK_BAR, BCM_LINK_POWER, BCM_LINK_ASIC, BCM_LINK_MAP };
/* Snapshot-based gate: host DMA must already be stopped; only
 * non-DMA MAC receive/transmit and wake filters may be quiesced. */
enum bcm_own_reason { BCM_OWN_NONE, BCM_OWN_TIMEOUT, BCM_OWN_PCI,
    BCM_OWN_PCIE, BCM_OWN_PENDING, BCM_OWN_APE, BCM_OWN_WINDOW,
    BCM_OWN_SRAM, BCM_OWN_CONFIG, BCM_OWN_MAC, BCM_OWN_RX,
    BCM_OWN_TX, BCM_OWN_COAL, BCM_OWN_READ_DMA, BCM_OWN_WRITE_DMA,
    BCM_OWN_COMMAND, BCM_OWN_STOP, BCM_OWN_ARBITER, BCM_OWN_MSI, BCM_OWN_HOST_ACCESS };
struct bcm_own_sample {
    uint32_t state, pci_window, mmio_window, signature, config;
    uint32_t mac, rx, tx, coal, read_dma, write_dma;
    uint32_t asic; /* independently verified live ASIC ID */
};
struct bcm_own_detail { enum bcm_own_reason reason; uint32_t reg,value; };
int bcm_own_check(const struct bcm_own_sample *,int isolated,
                  int check_firmware,struct bcm_own_detail *);
/* Return 1 for fully idle, 2 for the exact B0 alternate-order ambiguity
 * (PCI isolation and canonical recheck mandatory), 0 for refusal. */
int bcm_pre_access_check(const struct bcm_own_sample *,uint32_t host,
                         uint32_t selector,uint32_t mirror,struct bcm_own_detail *);
int bcm_sram_config_read(struct bcm_control *,unsigned,uint32_t *);
/* Testable mechanism-1 transport: caller serializes the host port pair.
 * Write permissions are restricted to a prevalidated host-access RMW
 * or the observed register-selector clear and two SRAM selectors;
 * no PCI command or register/SRAM data writes. */
struct bcm_cfg_ports {
    void *ctx;
    uint32_t (*in)(void *,uint16_t);
    void (*out)(void *,uint16_t,uint32_t);
};
int bcm_host_access_plan(uint32_t before,uint32_t *after);
int bcm_reg_selector_known(uint32_t pci,uint32_t mmio);
int bcm_host_state_same(uint32_t before,uint32_t after);
int bcm_cfg_cycle(const struct bcm_cfg_ports *,uint32_t address,int write,
                  uint32_t expected,uint32_t value,uint32_t *observed);
/* Only for a separately certified reset transaction with PCI master off.
 * SRAM offset allowlist is mailbox and supported ring RCBs only. */
int bcm_owned_sram_cycle(const struct bcm_cfg_ports *,uint32_t pci_base,
    unsigned offset,int write,uint32_t *value);
struct bcm_access_trace {
    uint32_t host_before,host_after,config_sig,direct_sig;
    uint32_t reg_before,reg_after,reg_mmio_before,reg_mmio_after;
    uint32_t dma_raw,dma_alternate,dma_canonical,command_before,command_after;
    unsigned sampled,paths,reg_sampled,dma_sampled,dma_canonical_sampled,command_sampled;
};
struct bcm_link_result {
    enum bcm_link_stage stage;
    struct bcm_phy_link link;
    uint32_t raw_phy;
    uint16_t initial_bmcr;
    struct bcm_own_detail ownership;
    struct bcm_access_trace access;
};
int bcm_phy_start(struct bcm_control *,struct bcm_link_result *);
int bcm_pci_link_start(struct bcm_link_result *);
#endif


