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
    uint8_t address[4], mask[4], gateway[4], dns[4];
};
int network_link_start(const struct network_link *link, uint32_t timeout_ms);
enum network_link_state network_link_poll(struct network_lease *lease);
void network_link_stop(void);
/* Bounded asynchronous service API, serialized with the network pump.
 * One request at a time, IPv4 only. Not a POSIX/Chromium sockets ABI. */
enum network_probe_kind { NETWORK_PROBE_DNS, NETWORK_PROBE_PING, NETWORK_PROBE_TCP };
enum network_probe_state { NETWORK_PROBE_IDLE, NETWORK_PROBE_WAIT, NETWORK_PROBE_OK, NETWORK_PROBE_ERROR };
struct network_probe_result { enum network_probe_state state; uint8_t address[4]; uint32_t elapsed_ms; };
int network_probe_start(enum network_probe_kind,const char *host,uint16_t port,uint32_t timeout_ms);
enum network_probe_state network_probe_get(struct network_probe_result *);
void network_probe_cancel(void);

#endif

