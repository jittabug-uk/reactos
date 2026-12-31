#ifndef NINJA_AR9287_TX_H
#define NINJA_AR9287_TX_H
#include <stdint.h>
#define AR9287_AUTH_BYTES 30u
#define AR9287_TX_WIRE_MAX 1548u
#define AR9287_TX_QUEUE 0u
#define AR9287_TX_POLLS 50u
/* AR9002 96-byte hardware descriptor, padded to 128 bytes. */
struct ar9287_tx_desc {
    uint32_t link,data,ctl[12],status[10],pad[8];
};
struct ar9287_tx_plan {
    uint32_t desc_phys,buf_phys;
    uint8_t station[6],bssid[6],channel,chain,power;
    uint16_t sequence,airtime;
};
/* Single open-system authentication request. No data, keys or arbitrary
 * frames. Rate 6 Mbps OFDM; airtime/power/chain must be verified by backend. */
int ar9287_tx_prepare(const struct ar9287_tx_plan *,struct ar9287_tx_desc *,
                      uint8_t *frame);
/* Software-CCMP ciphertext MPDU, no FCS. Only ordinary ToDS data,
 * pairwise key ID zero, exact station/AP and sequence. This checks
 * geometry, NOT MIC or policy. A protected bit alone proves nothing. */
int ar9287_tx_prepare_protected(const struct ar9287_tx_plan *,struct ar9287_tx_desc *,
                               const uint8_t *,unsigned);
/* Pre-key association and EAPOL only. Shape checks do not establish
 * authorization or MIC validity. Association frame is the exact narrow
 * WPA2 join request, EAPOL wrapper accepts only station M2/M4. */
#define AR9287_EAPOL_WIRE_MAX 153u
int ar9287_tx_prepare_assoc(const struct ar9287_tx_plan *,struct ar9287_tx_desc *,
                            const uint8_t *,unsigned);
unsigned ar9287_tx_eapol(const struct ar9287_tx_plan *,const uint8_t *,unsigned,
                          uint8_t [AR9287_EAPOL_WIRE_MAX]);
enum ar9287_tx_phase {
    AR_TX_PREFLIGHT=1,AR_TX_STAGE,AR_TX_MASTER,AR_TX_START,AR_TX_WAIT,
    AR_TX_STOP,AR_TX_ISOLATE,AR_TX_COMPLETE,AR_TX_QUEUE,
    AR_TX_RX_STAGE,AR_TX_RX_START,AR_TX_RX_STOP,AR_TX_RX_COLLECT
};
enum ar9287_tx_result { AR_TX_REFUSED=0, AR_TX_ACKED=1, AR_TX_NO_ACK=2 };
struct ar9287_tx_trace {
    unsigned phase,reg,polls,quarantine,isolated,rf_quiet;
    uint32_t observed,status1,status9;
    uint32_t detector_before,detector_after,temp_field;
    unsigned detector_sampled,temp_ready;
    unsigned rx_verified,auth_response,auth_status;
};
/* The backend must enforce its own independent physical authorization.
 * guard independently certifies precise silicon, ownership, awake PHY,
 * active-channel regulatory permission, RF switch, calibrated per-rate
 * power, approved AP/rate/chain/airtime, global MAC timing, blocked
 * RX/auto TX/interrupts and expected BME state on every call.
 * Queue/DCU mapping is staged by the executor with BME off.
 * arena certifies pinned separate below-4G DMA pages and coherent mappings.
 * sync(to_device) orders and synchronizes DMA memory; sync(0) is called
 * only after PCI isolation and drain. isolate must independently verify
 * RF quiet and BME off without accessing unowned MMIO, even on failure.
 * wait_ms is bounded, guarantees elapsed time. No reuse on quarantine. */
struct ar9287_tx_io {
    void *ctx;
    int (*guard)(void *,const struct ar9287_tx_plan *,unsigned master);
    int (*arena)(void *,const struct ar9287_tx_plan *,const struct ar9287_tx_desc *,const uint8_t *);
    int (*read)(void *,unsigned,uint32_t *);
    int (*write)(void *,unsigned,uint32_t);
    int (*set_master)(void *,unsigned);
    int (*drained)(void *);
    int (*sync)(void *,unsigned);
    int (*wait_ms)(void *);
    int (*isolate)(void *);
};
enum ar9287_tx_result ar9287_tx_run(const struct ar9287_tx_plan *,
    struct ar9287_tx_desc *,uint8_t *frame,
    const struct ar9287_tx_io *,struct ar9287_tx_trace *);
/* Optional bounded RX transaction sharing the same PCI master owner.
 * Stage only with BME off, start RX before TXE, stop RX before removing
 * BME, collect only after drain/sync. Backend independently guards every
 * access and pins a distinct RX arena; failure quarantines both arenas. */
struct ar9287_tx_rx_io {
    int (*stage)(void *);
    int (*start)(void *);
    int (*stop)(void *);
    int (*collect)(void *);
};
enum ar9287_tx_result ar9287_tx_run_exchange(const struct ar9287_tx_plan *,
    struct ar9287_tx_desc *,uint8_t *,const struct ar9287_tx_io *,
    const struct ar9287_tx_rx_io *,struct ar9287_tx_trace *);
/* Additional independent authorization before EVERY MMIO access:
 * backend binds exact ciphertext, generation, installed key, PN,
 * length-specific airtime and kernel-owned approved plaintext. Must
 * remain true even during stop. Not a substitute for io->guard.
 * DMA buffer must be pinned and at least AR9287_TX_WIRE_MAX bytes.
 * First-frame physical backend does not authorize protected frames. */
typedef int (*ar9287_tx_authorize)(void *,const struct ar9287_tx_plan *,const uint8_t *,unsigned);
enum ar9287_tx_result ar9287_tx_run_protected(const struct ar9287_tx_plan *,
    struct ar9287_tx_desc *,uint8_t *,const struct ar9287_tx_io *,struct ar9287_tx_trace *,
    const uint8_t *,unsigned,ar9287_tx_authorize);
/* Same guarded executor; backend must bind generation, closed controlled
 * port, exact management phase or M2/M4 MIC/session and immutable bytes. */
enum ar9287_tx_result ar9287_tx_run_handshake(const struct ar9287_tx_plan *,
    struct ar9287_tx_desc *,uint8_t *,const struct ar9287_tx_io *,struct ar9287_tx_trace *,
    const uint8_t *,unsigned,unsigned eapol,ar9287_tx_authorize);
/* Physical QCU/DCU aperture: only the single queue can be written.
 * All writes other than START/STOP require PCI BME off. */
int ar9287_tx_reg_readable(unsigned reg);
int ar9287_tx_reg_writable(const struct ar9287_tx_plan *,unsigned master,
                          unsigned reg,uint32_t before,uint32_t value);
/* Acknowledgments must reach the PCU while host RX DMA, automatic
 * ACK/CTS, hardware encryption and loopback remain disabled. */
int ar9287_tx_pcu_ready(uint32_t diag,uint32_t rx_control,uint32_t rxdp,
                       uint32_t rx_filter);
struct ar9287_rom;
struct ar9287_fresh_beacon;
/* Complete first physical auth-frame transaction, no recurring TX.
 * Explicit GB operator confirmation, exact fresh physical beacon,
 * factory OLPC + bounded power table, cold activation and isolated DMA.
 * ACK confirms only the frame, never association or internet access. */
struct ar9287_ini_trace;
struct ar9287_phy_trace;
enum ar9287_tx_result ar9287_pci_tx_auth(const struct ar9287_rom *,
    const struct ar9287_fresh_beacon *,unsigned confirmed_gb,
    unsigned sequence,struct ar9287_ini_trace *,struct ar9287_phy_trace *,
    struct ar9287_tx_trace *);
enum ar9287_exchange_rx_state { AR_EX_RX_OFF,AR_EX_RX_STAGED,AR_EX_RX_RUNNING,
    AR_EX_RX_BLOCKED,AR_EX_RX_FILTER_OFF,AR_EX_RX_STOPPED,AR_EX_RX_CLEARED };
/* Validate the shared RX aperture at each stable transition, excluding
 * pointer wrap, foreign DMA, auto response and premature BME removal. */
int ar9287_exchange_rx_ready(unsigned state,unsigned master,uint32_t base,unsigned count,
    uint32_t diag,uint32_t cr,uint32_t dp,uint32_t filter);
/* Same first-frame authorization, with a bounded, peer-only RX window.
 * Does not associate, enable automatic ACK or install keys. */
enum ar9287_tx_result ar9287_pci_auth_exchange(const struct ar9287_rom *,
    const struct ar9287_fresh_beacon *,unsigned,unsigned,struct ar9287_ini_trace *,
    struct ar9287_phy_trace *,struct ar9287_tx_trace *);
#endif
