#ifndef NINJA_AR9287_LINK_H
#define NINJA_AR9287_LINK_H
#include "wifi-ccmp.h"
#include "wpa2.h"
/* Driver-facing secure-data bridge. Key storage is owned by the WPA2
 * backend, not this adapter. The backend must preserve anti-reuse history
 * and group replay floors, verify entropy, stage both keys and confirm M4.
 * Supply only the live key bank for an accepted join/installed generation.
 * No production calibrated duplex backend exists yet. */
struct ar9287_link_keybank {
    uint64_t generation,tx_pn,pairwise_rx,group_rx;
    uint16_t sequence;
    uint8_t tk[16],gtk[16],gtk_index;
};
struct ar9287_link_io {
    void *ctx;
    /* Independent physical proof: exact device ownership, channel,
     * active regulatory permission, RF switch, calibrated TX power,
     * DMA/IRQ safety, closed autonomous queues, live keys and open port.
     * Recheck on every call, not just on attach. */
    int (*guard)(void *,const struct wifi_net_identity *,unsigned);
    /* Raw software-CCMP ciphertext, no FCS; copy before returning.
     * 1 verified TX ACK, 0 no ACK/failure. Backend calls guarded AR9002
     * executor using exact length/rate/sequence and verifies isolation.
     * RX returns raw FCS-verified, hardware-crypto-bypassed ciphertext
     * without FCS, after DMA stop/drain or equivalent safe ownership.
     * 0 empty, negative hardware failure. */
    int (*tx)(void *,const struct wifi_net_identity *,const uint8_t *,size_t);
    int (*rx)(void *,const struct wifi_net_identity *,uint8_t *,size_t);
    /* Independently stop radio/DMA, close port and revoke/wipe keys.
     * Must work after guard loss. Retain anti-reuse history. */
    int (*revoke)(void *,uint64_t);
};
struct ar9287_link {
    struct wifi_net net;
    const struct wpa2_join *join;
    const struct wpa2_keys *keys;
    struct ar9287_link_keybank *bank;
    const struct wifi_ccmp_crypto *crypto;
    const struct ar9287_link_io *io;
    uint64_t generation; /* retain even after stop/failure */
    unsigned active,quarantine;
    uint8_t wire[WIFI_CCMP_MAX],plain[WIFI_NET_MPDU_MAX];
};
/* Zero initialize once. All referenced state must outlive the session.
 * Stop with ar9287_link_stop(), not generic wifi_net_stop(). */
int ar9287_link_start(struct ar9287_link *,const struct wpa2_join *,const struct wpa2_keys *,
    struct ar9287_link_keybank *,const struct wifi_ccmp_crypto *,const struct ar9287_link_io *,uint32_t);
enum network_link_state ar9287_link_poll(struct ar9287_link *,struct network_lease *);
int ar9287_link_stop(struct ar9287_link *);
/* Owned software WPA2 key lifecycle and network attachment. The lower
 * radio must still provide a certified fresh beacon, calibrated active
 * channel, M4 TX ACK, port gating and isolated raw RX/TX.
 * Callbacks and context must remain valid until stop; serialized only.
 * No physical caller yet. No keys are passed to the radio backend. */
#define AR9287_KEY_HISTORY 16u
struct ar9287_station_io {
    struct wpa2_join_io join;
    struct wpa2_eapol_io eapol; /* nonce ignored in production */
    struct ar9287_link_io data;
    void *ctx;
    int (*send_m4)(void *,uint64_t,const uint8_t *,unsigned);
    int (*open_port)(void *,uint64_t);
};
struct ar9287_key_record {
    uint8_t fingerprint[20],station[6],ap[6];
    uint64_t floor;
    unsigned group;
};
struct ar9287_station {
    struct wpa2_connection connection;
    struct ar9287_link link;
    struct ar9287_link_keybank bank;
    struct wpa2_key_io key_io;
    struct wpa2_eapol_io eapol_io;
    struct ar9287_link_io data_io;
    const struct ar9287_station_io *io;
    struct ar9287_key_record history[AR9287_KEY_HISTORY];
    unsigned used,group_slot,staged,port,m4,quarantine,next_sequence;
};
int ar9287_station_start(struct ar9287_station *,const struct ar9287_station_io *,
    uint64_t,const struct wpa2_join_peer *,const uint8_t *,unsigned,unsigned,
    const uint8_t *,unsigned,uint32_t);
/* Deterministic nonce injection is compiled only for the host fixture. */
#ifdef NINJA_STATION_TEST
int ar9287_station_start_fixture(struct ar9287_station *,const struct ar9287_station_io *,
    uint64_t,const struct wpa2_join_peer *,const uint8_t *,unsigned,unsigned,
    const uint8_t *,unsigned,uint32_t);
#endif
enum network_link_state ar9287_station_poll(struct ar9287_station *,struct network_lease *);
int ar9287_station_stop(struct ar9287_station *);
#endif
