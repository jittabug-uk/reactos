#ifndef NINJA_WPA2_H
#define NINJA_WPA2_H
#include <stdint.h>
/* Offline, deliberately narrow WPA2-Personal/CCMP protocol model.
 * No radio, entropy source, association, key installation or transmit.
 * Provider callbacks return 1 on success and must not retain inputs.
 * PBKDF2 callback is fixed to 4096 iterations, HMAC-SHA1, 32-byte output.
 * Caller owns credential erasure and must supply a fresh CSPRNG nonce.
 * All buffers must be distinct and caller-owned. Never use real secrets
 * until kernel cryptography, secure entropy and key lifecycle are audited. */
#define WPA2_EAPOL_MAX 512u
#define WPA2_M2_BYTES 121u
enum wpa2_phase { WPA2_IDLE, WPA2_WAIT_M1, WPA2_WAIT_M3, WPA2_M3_MIC_OK, WPA2_FAILED };
struct wpa2_crypto {
    void *ctx;
    int (*pbkdf2_sha1)(void *,const uint8_t *,unsigned,const uint8_t *,unsigned,uint8_t[32]);
    int (*hmac_sha1)(void *,const uint8_t *,unsigned,const uint8_t *,unsigned,uint8_t[20]);
};
struct wpa2_session {
    enum wpa2_phase phase;
    uint8_t ap[6],station[6],snonce[32],anonce[32],pmk[32],ptk[48],replay[8];
};
/* RSN IE body (excluding element ID and length). Strict single
 * CCMP/PSK profile, no required PMF, no legacy or enterprise fallback. */
int wpa2_rsn_profile(const uint8_t *,unsigned);
int wpa2_pmk(const struct wpa2_crypto *,const uint8_t *,unsigned,
             const uint8_t *,unsigned,uint8_t[32]);
void wpa2_clear(struct wpa2_session *);
int wpa2_begin(struct wpa2_session *,const struct wpa2_crypto *,
               const uint8_t *,unsigned,const uint8_t *,unsigned,
               const uint8_t *,unsigned,const uint8_t[6],const uint8_t[6],
               const uint8_t[32]);
/* M1 must come from the separately verified association peer. M2 is a
 * host fixture only: no TX. Any unexpected/replayed frame is terminal.
 * M3 success means MIC verified ONLY. No unwrap, GTK, M4 or link state. */
int wpa2_m1(struct wpa2_session *,const struct wpa2_crypto *,const uint8_t[6],
            const uint8_t[6],const uint8_t *,unsigned,uint8_t[WPA2_M2_BYTES]);
int wpa2_m3(struct wpa2_session *,const struct wpa2_crypto *,const uint8_t[6],
            const uint8_t[6],const uint8_t *,unsigned);
#endif
