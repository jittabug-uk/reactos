#ifndef NINJA_BCM57785_HW_H
#define NINJA_BCM57785_HW_H
#include "bcm57785-rings.h"

/* Register backend only. No PCI binding, reset, bus-master enable or DMA
 * engine start. All callbacks require sole ownership and serialization.
 * SRAM addresses are NIC offsets, NOT BAR offsets. */
/* Host-stack indication is separate from reset and endian setup. */
#define BCM_GRC_DMA_MODE 0x04120034u
#define BCM_GRC_HOST_STACK 0x00010000u
#define BCM_GRC_LIVE_MODE (BCM_GRC_DMA_MODE|BCM_GRC_HOST_STACK)
#define BCM_STD_RCB_FLAGS ((BCM_RX_COUNT<<16)|(BCM_RX_DMA_BYTES<<2))
enum bcm_space { BCM_MMIO, BCM_SRAM };
struct bcm_hw_io {
    void *ctx;
    int (*read)(void *,enum bcm_space,unsigned,uint32_t *);
    int (*write)(void *,enum bcm_space,unsigned,uint32_t);
    /* Certify reset/quiescent state, PCI bus mastering OFF, correct
     * register endian and host descriptor mode. */
    int (*quiescent)(void *);
    /* Certify correct engine start, same arena and settings, legacy
     * 32-byte status mode, FCS-inclusive RX, no jumbo/RSS/EAV/offloads. */
    int (*ready)(void *);
    /* Obtain an ordered, coherent 32-byte legacy status snapshot. */
    int (*snapshot)(void *,uint32_t words[8]);
};
/* Additional BCM57765-family queue engine check after the PCI/MAC/RDMA/
 * WDMA/coalescing isolation gates. This does NOT establish reset ownership. */
int bcm_dma_queues_idle(void *ctx,int (*guard)(void *),
    int (*read)(void *,enum bcm_space,unsigned,uint32_t *),
    unsigned *failed_reg,uint32_t *observed);
/* Shared start/live queue control policy for the single-ring configuration. */
int bcm_hw_queue_mode_live(uint32_t chip,unsigned reg,uint32_t observed);
enum bcm_hw_state { BCM_HW_NEW, BCM_HW_STAGED, BCM_HW_LIVE, BCM_HW_FAULT };
struct bcm_hw {
    struct bcm_hw_io io;
    struct bcm_rings rings;
    enum bcm_hw_state state;
    unsigned tx,rx,ret;
    uint32_t chip_id;
    int rx_published;
    const char *phase;
};
/* Fresh zero-initialized state and dedicated DMA arena. A failed or
 * detached instance cannot be reused until external shutdown/reset. */
int bcm_hw_stage(struct bcm_hw *,const struct bcm_hw_io *,
                 volatile struct bcm_dma *,uint64_t phys,uint32_t chip_id);
int bcm_hw_attach(struct bcm_hw *,const uint8_t mac[6],struct network_link *);
/* Read-only MAC counters; bitmap marks successful reads. Counters are
 * clear-on-read in the reference statistics routines. */
enum bcm_mac_counter { BCM_MAC_TX_UCAST, BCM_MAC_TX_BCAST, BCM_MAC_RX_UCAST,
    BCM_MAC_RX_BCAST, BCM_MAC_RX_FCS, BCM_MAC_RX_NO_BD, BCM_MAC_RX_DISCARDS, BCM_MAC_COUNTER_COUNT };
struct bcm_mac_counters { uint32_t value[BCM_MAC_COUNTER_COUNT],valid; };
void bcm_hw_mac_counters(struct bcm_hw *,struct bcm_mac_counters *);
void bcm_hw_quarantine(struct bcm_hw *);
/* Explicit start/stop transaction after complete controller reset and PCI
 * restoration. owned() must validate exact device and mappings, and allow
 * only this session's enabled engines. set_master(0) must remain callable
 * on failure, and verify BME is off. On every failure the arena stays pinned. */
struct bcm_run_io {
    void *ctx;
    int (*owned)(void *);
    int (*set_master)(void *,int);
    void (*delay_us)(void *,unsigned);
    /* Preserve primary backend diagnostics before rollback overwrites them. */
    void (*record_failure)(void *);
};
int bcm_hw_start(struct bcm_hw *,const struct bcm_hw_io *,const struct bcm_run_io *,
    volatile struct bcm_dma *,uint64_t,uint32_t,const uint8_t mac[6],
    unsigned mbps,int full_duplex,struct network_link *);
int bcm_hw_stop(struct bcm_hw *,const struct bcm_run_io *);

/* Reconnect may never be authorized by a fault/implicit close. The
 * hardware caller separately verifies identity, idle and PCIe drain. */
static inline int bcm_reconnect_permitted(int explicit_disconnect,int drained,int stop_ok,
        int isolated,int idle,unsigned prior_reconnects){
    return explicit_disconnect&&drained&&stop_ok&&isolated&&idle&&prior_reconnects<2;
}
#endif

