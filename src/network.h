#ifndef NINJA_NETWORK_H
#define NINJA_NETWORK_H
#include <stdint.h>
#include <stddef.h>
/* An isolated virtual Ethernet adapter used to exercise the actual lwIP core.
 * Never transmits on a physical adapter. Result bitmask documents actual tests. */
enum { NET_TEST_ARP=1, NET_TEST_ICMP=2, NET_TEST_BAD_CHECKSUM=4,
       NET_TEST_UDP=8, NET_TEST_DHCP=16 };
unsigned network_selftest(void);
/* Native Ethernet driver boundary. Frames exclude FCS and VLAN tags.
 * Calls must be serialized in the kernel thread (not IRQ context).
 * send: copy bytes before return, 0 success, negative failure.
 * recv: copy at most capacity bytes, positive length, 0 empty, negative fault.
 * Driver owns DMA buffers, initialization and reset; this layer owns lwIP.
 * Only one session is supported. No traffic until explicitly started. */
struct network_link {
    void *context;
    uint8_t mac[6];
    int (*send)(void *, const uint8_t *, size_t);
    int (*recv)(void *, uint8_t *, size_t);
};
enum network_link_state {
    NETWORK_LINK_IDLE, NETWORK_LINK_WAITING, NETWORK_LINK_LEASED, NETWORK_LINK_FAILED
};
struct network_lease {
    uint8_t address[4], mask[4], gateway[4];
};
int network_link_start(const struct network_link *link, uint32_t timeout_ms);
enum network_link_state network_link_poll(struct network_lease *lease);
void network_link_stop(void);
#endif
