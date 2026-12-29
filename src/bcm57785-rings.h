#ifndef NINJA_BCM57785_RINGS_H
#define NINJA_BCM57785_RINGS_H
#include "network.h"

/* BCM57785 legacy single-queue, standard MTU, 32-bit little-endian
 * descriptor words with non-frame word swapping ON, byte swapping OFF.
 * No register accesses, reset, bus-mastering or device activation here.
 * A future PCI backend must independently configure and verify this mode,
 * reserve the coherent DMA arena until device shutdown is confirmed, and
 * supply an ordered status snapshot and mailbox writes. */
#define BCM_TX_COUNT 512u
#define BCM_RX_COUNT 512u
#define BCM_BUF_BYTES 2048u
/* Standard receive DMA transfer limit, independent of backing stride. */
#define BCM_RX_DMA_BYTES 1536u
#define BCM_MAX_FRAME 1514u
#define BCM_MIN_FRAME 14u
#define BCM_RX_BUFFERS (BCM_RX_COUNT - 1u)
struct bcm_tx_bd { uint32_t addr_hi, addr_lo, len_flags, vlan; };
struct bcm_rx_bd {
    uint32_t addr_hi, addr_lo, index_len, type_flags;
    uint32_t checksums, error_vlan, rss, opaque;
};
struct bcm_dma {
    struct bcm_tx_bd tx[BCM_TX_COUNT] __attribute__((aligned(4096)));
    struct bcm_rx_bd rx[BCM_RX_COUNT] __attribute__((aligned(4096)));
    struct bcm_rx_bd ret[BCM_RX_COUNT] __attribute__((aligned(4096)));
    uint32_t status[32] __attribute__((aligned(128)));
    uint8_t tx_buf[BCM_TX_COUNT][BCM_BUF_BYTES] __attribute__((aligned(4096)));
    uint8_t rx_buf[BCM_RX_BUFFERS][BCM_BUF_BYTES] __attribute__((aligned(4096)));
};
struct bcm_snapshot { unsigned tx_cons, rx_cons, ret_prod; };
enum bcm_mailbox { BCM_TX_PRODUCER, BCM_RX_PRODUCER, BCM_RETURN_CONSUMER };
struct bcm_ring_io {
    void *ctx;
    /* Nonzero is success. Snapshot must be coherent, ordered after device DMA. */
    int (*snapshot)(void *, struct bcm_snapshot *);
    /* Nonzero is success. Backend must order producer writes after DMA data. */
    int (*notify)(void *, enum bcm_mailbox, unsigned next_index);
};
struct bcm_rings {
    volatile struct bcm_dma *dma;
    struct bcm_ring_io io;
    uint32_t phys, cookie[BCM_RX_BUFFERS], next_cookie;
    unsigned tx_prod, tx_cons, rx_prod, rx_cons, ret_cons, rx_inflight;
    uint32_t tx_submitted,tx_completed,rx_fetched,rx_completed,rx_delivered,rx_dropped;
    unsigned ret_prod;
    /* 0: free, 1: descriptor offered, 2: descriptor fetched by NIC */
    uint8_t rx_owner[BCM_RX_BUFFERS];
    uint16_t rx_id[BCM_RX_COUNT];
    int prepared, active, fault;
};
/* Pure preparation, with device DMA disabled. Arena and state must not alias.
 * Must not repeat preparation until prior DMA ownership is conclusively ended. */
int bcm_rings_prepare(struct bcm_rings *, volatile struct bcm_dma *, uint64_t phys,
                      const struct bcm_ring_io *);
int bcm_rings_link(struct bcm_rings *, const uint8_t mac[6], struct network_link *);
/* Read final indices without publishing or consuming a descriptor. */
int bcm_rings_poll(struct bcm_rings *);
void bcm_rings_detach(struct bcm_rings *); /* blocks callbacks; NOT a device shutdown */
int bcm_legacy_status(const volatile uint32_t words[8], struct bcm_snapshot *);
#endif

