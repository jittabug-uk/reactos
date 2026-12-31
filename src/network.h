#ifndef NINJA_NETWORK_H
#define NINJA_NETWORK_H
#include <stdint.h>
#include <stddef.h>
/* An isolated virtual Ethernet adapter used to exercise the actual lwIP core.
 * Never transmits on a physical adapter. Result bitmask documents actual tests. */
enum { NET_TEST_ARP=1, NET_TEST_ICMP=2, NET_TEST_BAD_CHECKSUM=4,
       NET_TEST_UDP=8, NET_TEST_DHCP=16 };
unsigned network_selftest(void);
/* Consume an automatic start before touching hardware. Manual start or
 * explicit disconnect sets the same per-boot latch. A failed attempt does
 * not re-arm it. Eligibility is established by cached exact PCI identity,
 * not by a live probe; drivers still enforce their own safety gates. */
static inline int network_autostart_claim(unsigned *claimed,int active,int eligible){
    if(!claimed||*claimed||active||!eligible)return 0;
    *claimed=1;return 1;
}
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
/* Ownership observation for serialized alternative transport lifecycle. */
int network_link_owned_by(const void *context);
/* Serialized preflight; never detach an existing Ethernet session. */
int network_link_available(void);
/* Bounded asynchronous service API, serialized with the network pump.
 * One request at a time, IPv4 only. Not a POSIX/Chromium sockets ABI. */
enum network_probe_kind { NETWORK_PROBE_DNS, NETWORK_PROBE_PING, NETWORK_PROBE_TCP };
enum network_probe_state { NETWORK_PROBE_IDLE, NETWORK_PROBE_WAIT, NETWORK_PROBE_OK, NETWORK_PROBE_ERROR };
struct network_probe_result { enum network_probe_state state; uint8_t address[4]; uint32_t elapsed_ms; };
int network_probe_start(enum network_probe_kind,const char *host,uint16_t port,uint32_t timeout_ms);
enum network_probe_state network_probe_get(struct network_probe_result *);
void network_probe_cancel(void);

/* One bounded client endpoint, numeric IPv4 destination (resolve via probe).
 * Send returns accepted byte count, 0 would-block or -1 failure. TCP reads
 * return bytes or 0 would-block/EOF (check status); UDP preserves datagrams. */
enum network_app_kind { NETWORK_APP_TCP, NETWORK_APP_UDP };
enum network_app_state { NETWORK_APP_IDLE, NETWORK_APP_CONNECTING, NETWORK_APP_OPEN,
    NETWORK_APP_EOF, NETWORK_APP_ERROR };
int network_app_open(enum network_app_kind,const uint8_t [4],uint16_t,uint32_t);
enum network_app_state network_app_status(void);
int network_app_send(const void *,size_t);
int network_app_read(void *,size_t);
void network_app_close(void);
/* Nonblocking Mbed TLS BIO adapter only, not a TLS implementation. */
struct network_tls_bio { uint32_t generation; };
int network_tls_bio_init(struct network_tls_bio *);
int network_tls_bio_send(void *,const unsigned char *,size_t);
int network_tls_bio_recv(void *,unsigned char *,size_t);
#define NETWORK_HTTP_HEADER_MAX 2048u
#define NETWORK_HTTP_BODY_MAX 16384u
enum network_http_state { NETWORK_HTTP_IDLE, NETWORK_HTTP_WAIT, NETWORK_HTTP_OK, NETWORK_HTTP_ERROR, NETWORK_HTTP_REDIRECT };
/* 1 complete body, 2 complete redirect, 0 incomplete, -1 refused.
 * Redirects are not followed by the transport. */
int network_http_decode(const uint8_t *,size_t,int,size_t *,size_t *);
/* Exact unique Location from a complete redirect header, no NUL promise. */
const uint8_t *network_http_location(const uint8_t *,size_t,size_t *);
int network_http_start(const char *,const char *);
/* Explicit trusted TLS provider required; no plaintext fallback. */
struct https_provider;
int network_https_start(const char *,const char *,const struct https_provider *);
enum network_http_state network_http_poll(void);
const uint8_t *network_http_body(size_t *);
const uint8_t *network_http_headers(size_t *);
/* Cancel only an in-flight HTTP request; never disconnect Ethernet. */
void network_http_cancel(void);

#endif

