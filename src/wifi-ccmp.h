#ifndef NINJA_WIFI_CCMP_H
#define NINJA_WIFI_CCMP_H
#include "wifi-net.h"
/* Restricted non-QoS three-address CCMP-128 codec. No key storage,
 * association, RF access or authorization. Callers must independently
 * verify the port, peer, generation, FCS and key selection, and retain
 * unique per-key TX PN and per-transmitter/key RX PN across retries,
 * reinstallations and reconnects. Never reset a counter on key reuse.
 * Serialized only, independent buffers; provider must implement AES-CCM
 * with 13-byte nonce, 22-byte AAD, 8-byte tag and no padding. */
#define WIFI_CCMP_MAX (WIFI_NET_MPDU_MAX+16u)
#define WIFI_CCMP_PN_MAX UINT64_C(0xffffffffffff)
struct wifi_ccmp_crypto {
    void *ctx;
    int (*seal)(void *,const uint8_t key[16],const uint8_t nonce[13],
                const uint8_t aad[22],const uint8_t *,size_t,uint8_t *,uint8_t tag[8]);
    int (*open)(void *,const uint8_t key[16],const uint8_t nonce[13],
                const uint8_t aad[22],const uint8_t *,size_t,const uint8_t tag[8],uint8_t *);
};
/* Output excludes FCS. Input has protected FC already, but is plaintext.
 * Counter is consumed BEFORE provider invocation, even on failure. */
size_t wifi_ccmp_seal(const struct wifi_ccmp_crypto *,const uint8_t key[16],
    unsigned key_id,uint64_t *tx_pn,const uint8_t *,size_t,uint8_t *,size_t);
/* Input excludes FCS; caller verifies it. RX counter advances only after
 * authenticating the tag. On failure no plaintext is returned. */
size_t wifi_ccmp_open(const struct wifi_ccmp_crypto *,const uint8_t key[16],
    unsigned expected_key_id,uint64_t *rx_pn,const uint8_t *,size_t,uint8_t *,size_t);
#endif
