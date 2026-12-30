#ifndef NINJA_WPA2_H
#define NINJA_WPA2_H
#include <stdint.h>
/* Offline, deliberately narrow WPA2-Personal/CCMP protocol model.
 * No radio, entropy source, physical association, key cache or transmit.
 * Provider callbacks return 1 on success and must not retain inputs.
 * PBKDF2 callback is fixed to 4096 iterations, HMAC-SHA1, 32-byte output.
 * Caller owns credential erasure and must supply a fresh CSPRNG nonce.
 * All buffers must be distinct and caller-owned. Never use real secrets
 * until kernel cryptography, secure entropy and key lifecycle are audited. */
#define WPA2_EAPOL_MAX 512u
#define WPA2_M2_BYTES 121u
enum wpa2_phase { WPA2_IDLE, WPA2_WAIT_M1, WPA2_WAIT_M3, WPA2_M3_MIC_OK, WPA2_FAILED, WPA2_KEYS_MODELED };
struct wpa2_crypto {
    void *ctx;
    int (*pbkdf2_sha1)(void *,const uint8_t *,unsigned,const uint8_t *,unsigned,uint8_t[32]);
    int (*hmac_sha1)(void *,const uint8_t *,unsigned,const uint8_t *,unsigned,uint8_t[20]);
};
struct wpa2_session {
    enum wpa2_phase phase;
    uint8_t ap[6],station[6],snonce[32],anonce[32],pmk[32],ptk[48],replay[8],rsn[26],rsn_len;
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
/* Guarded model-only key lifecycle. No physical driver is bound.
 * RFC3394 unwrap verifies the standard integrity value and returns exactly
 * n-8 bytes on success. All callbacks are synchronous, serialized, and
 * must not retain pointers to caller buffers. The backend owns the secure
 * key copies and must never reset counters for a previously used generation
 * OR reuse a temporal key across generations. It must retain a protected
 * keyed fingerprint/history to detect prior TK use; for a retained GTK/peer
 * it must preserve the highest authenticated receive PN (max of prior PN
 * and supplied RSC). A new generation alone is not proof of fresh keys.
 * guard certifies association/peer, monotonic generation, closed port,
 * secure entropy, verified CCMP implementation and exclusive key ownership.
 * stage atomically stages both keys with data blocked, pairwise TX PN=0
 * (first allocated PN=1), pairwise RX replay=0, group RX replay >= RSC.
 * GTK is receive-only. send_m4 confirms transmission of exactly the bytes
 * provided, without releasing the controlled port. open_port atomically
 * rechecks authorization and publishes the staged keys. revoke closes the
 * port and wipes all live keys/counters even after ownership loss, retaining
 * only anti-reuse history as required above; failures
 * quarantine the backend. Backend must enforce these checks independently.
 * No callback may be implemented by merely setting a software ready flag.
 * This API does not implement CCMP data encryption or rekeying. */
#define WPA2_M4_BYTES 99u
enum wpa2_keys_phase { WPA2_KEYS_CLOSED, WPA2_KEYS_STAGING,
    WPA2_KEYS_READY, WPA2_KEYS_QUARANTINED };
struct wpa2_key_io {
    void *ctx;
    int (*unwrap)(void *,const uint8_t kek[16],const uint8_t *,unsigned,uint8_t *);
    int (*guard)(void *,uint64_t,const uint8_t ap[6],const uint8_t station[6]);
    int (*stage)(void *,uint64_t,const uint8_t tk[16],const uint8_t gtk[16],
                 unsigned gtk_index,const uint8_t group_rsc[6]);
    int (*send_m4)(void *,uint64_t,const uint8_t *,unsigned);
    int (*open_port)(void *,uint64_t);
    int (*revoke)(void *,uint64_t);
};
struct wpa2_keys {
    enum wpa2_keys_phase phase;
    uint64_t generation; /* retained after failure/disconnect; do not reset */
    const struct wpa2_key_io *io; /* must outlive state until closed */
};
/* State must be zero initialized once. A live or quarantined generation
 * cannot be replaced. Never reinstall keys on repeated M3. Failure after
 * reservation revokes the generation; explicit disconnect is required.
 * The old MIC-only API remains unchanged and cannot reach this state. */
int wpa2_install_m3(struct wpa2_session *,const struct wpa2_crypto *,
    struct wpa2_keys *,const struct wpa2_key_io *,uint64_t,
    const uint8_t ap[6],const uint8_t station[6],const uint8_t *,unsigned);
int wpa2_keys_disconnect(struct wpa2_keys *);
/* Management exchange for a future real STA transport. No credentials,
 * EAPOL or controlled-port authorization is part of this exchange.
 * All RX frames include FCS, and must be verified by the backend as
 * current-channel receiver completions. TX frames omit FCS. The backend
 * certifies active regulatory policy, calibrated radio, peer selection,
 * fresh generation, closed port and safe DMA on every guard; send()
 * confirms actual management transmission/ACK, not association. Each
 * recv() consumes at most one frame (0 empty, -1 failure); wait() provides
 * a bounded elapsed interval. Abort independently stops radio/DMA and
 * closes the port, usable after guard loss. No physical backend is wired. */
#define WPA2_JOIN_FRAME_MAX 1024u
#define WPA2_JOIN_POLLS 50u
enum wpa2_join_phase { WPA2_JOIN_IDLE, WPA2_JOIN_AUTH, WPA2_JOIN_ASSOC,
    WPA2_JOIN_ACCEPTED, WPA2_JOIN_FAILED, WPA2_JOIN_QUARANTINED };
struct wpa2_join_peer {
    uint8_t ap[6],station[6],ssid[32],ssid_len,channel;
};
struct wpa2_join_io;
struct wpa2_join {
    enum wpa2_join_phase phase;
    uint64_t generation;
    struct wpa2_join_peer peer;
    const struct wpa2_join_io *io; /* must outlive an accepted association */
    uint8_t ap_rsn[26],ap_rsn_len;
    uint16_t aid;
};
struct wpa2_join_io {
    void *ctx;
    int (*guard)(void *,uint64_t,const struct wpa2_join_peer *);
    int (*send)(void *,uint64_t,const uint8_t *,unsigned);
    int (*recv)(void *,uint64_t,uint8_t *,unsigned);
    int (*wait)(void *);
    int (*abort)(void *,uint64_t);
};
/* fresh_beacon must have been received in this generation, not cached
 * scan output; backend guard independently verifies freshness.
 * Success is an accepted association response ONLY, not security or
 * permission to start DHCP. On failure the generation remains consumed. */
/* Exact selected-peer profile including FCS, SSID, channel, RSN and
 * management rate. No I/O or freshness assertion. */
int wpa2_join_beacon_valid(const struct wpa2_join_peer *,const uint8_t *,unsigned);
int wpa2_join_run(struct wpa2_join *,const struct wpa2_join_io *,uint64_t,
    const struct wpa2_join_peer *,const uint8_t *fresh_beacon,unsigned,
    unsigned initial_sequence);
int wpa2_join_disconnect(struct wpa2_join *,const struct wpa2_join_io *);
/* End-to-end narrow association + pairwise four-way handshake coordinator.
 * RX supplies current-generation 802.11 frames WITH FCS; the transport
 * must verify DMA ownership, channel and hardware crypto bypass. Only
 * exact unfragmented FromDS EAPOL frames from our chosen AP are accepted.
 * send_m2 must confirm ACK of the exact payload, no ordinary plaintext.
 * nonce must use a trusted CSPRNG (no timestamp or weak fallback).
 * All I/O objects must outlive the connection; no physical caller yet. */
#define WPA2_CONNECT_POLLS 50u
struct wpa2_eapol_io {
    void *ctx;
    int (*guard)(void *,uint64_t,const struct wpa2_join_peer *);
    int (*nonce)(void *,uint64_t,uint8_t [32]);
    int (*recv)(void *,uint64_t,uint8_t *,unsigned);
    int (*send_m2)(void *,uint64_t,const uint8_t *,unsigned);
    int (*wait)(void *);
};
enum wpa2_connect_phase { WPA2_CONNECT_IDLE,WPA2_CONNECT_JOIN,
    WPA2_CONNECT_M1,WPA2_CONNECT_M3,WPA2_CONNECT_SECURE,
    WPA2_CONNECT_FAILED,WPA2_CONNECT_QUARANTINED };
struct wpa2_connection {
    struct wpa2_join join;
    struct wpa2_keys keys;
    uint64_t generation;
    enum wpa2_connect_phase phase;
};
int wpa2_connect(struct wpa2_connection *,const struct wpa2_crypto *,
    const struct wpa2_join_io *,const struct wpa2_key_io *,const struct wpa2_eapol_io *,
    uint64_t,const struct wpa2_join_peer *,const uint8_t *beacon,unsigned beacon_len,
    unsigned sequence,const uint8_t *password,unsigned password_len);
int wpa2_connect_stop(struct wpa2_connection *);
#endif
