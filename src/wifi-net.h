#ifndef NINJA_WIFI_NET_H
#define NINJA_WIFI_NET_H
#include "network.h"
/* Model-only boundary for a future authenticated infrastructure STA.
 * A protected FC bit is NOT proof of encryption or authentication.
 * The backend must verify association, pairwise/group key installation,
 * controlled port, authorization and generation on EVERY invocation.
 * No production backend exists; do not wire this to passive AR9287 RX
 * or WPA2_M3_MIC_OK. Neither can establish a controlled port. */
#define WIFI_NET_ETH_MAX 1514u
#define WIFI_NET_MPDU_MAX 1532u
struct wifi_net_identity {
    uint8_t station[6],bssid[6];
    uint64_t generation; /* nonzero, unique across key/association lifetime */
};
struct wifi_net_transport {
    void *context;
    struct wifi_net_identity identity;
    int (*authorized)(void *,const struct wifi_net_identity *);
    /* Plaintext staging frame ONLY. Backend must atomically recheck
     * identity/port, allocate sequence and unique CCMP PN, encrypt/authenticate,
     * append hardware framing and copy bytes before returning 0. */
    int (*send_protected)(void *,const struct wifi_net_identity *,const uint8_t *,size_t);
    /* Return normalized plaintext MPDU after verified CCMP integrity,
     * replay, peer/key/PN checks, with protected FC retained; no IV, MIC,
     * FCS or padding. 0 empty, negative failure. Never return raw RX bytes. */
    int (*recv_verified)(void *,const struct wifi_net_identity *,uint8_t *,size_t);
};
struct wifi_net {
    struct wifi_net_transport transport;
    unsigned active,tx,rx,dropped;
    enum network_link_state state;
    uint8_t scratch[WIFI_NET_MPDU_MAX];
};
/* Non-QoS, 3-address data, single unfragmented MSDU, IPv4 or ARP only.
 * These independent conversions require distinct input/output buffers.
 * They do NOT encrypt, decrypt or authenticate frames. */
size_t wifi_net_pack(const struct wifi_net_identity *,const uint8_t *,size_t,uint8_t *,size_t);
size_t wifi_net_unpack(const struct wifi_net_identity *,const uint8_t *,size_t,uint8_t *,size_t);
/* Serialized, zero-initialized adapter; no automatic retry or Ethernet
 * takeover. Only this exact owned session may be stopped. */
int wifi_net_start(struct wifi_net *,const struct wifi_net_transport *,uint32_t);
enum network_link_state wifi_net_poll(struct wifi_net *,struct network_lease *);
void wifi_net_stop(struct wifi_net *);
#endif
