#ifndef NINJA_AR9287_SCAN_H
#define NINJA_AR9287_SCAN_H
#include <stdint.h>
#include "ar9287-eeprom.h"
#include "wpa2.h"

#define AR9287_RX_MAX 63u
#define AR9287_RX_TAIL_RESERVE 16u
#define AR9287_RX_BYTES 3872u
#define AR9287_AP_MAX 32u
#define AR9287_SSID_MAX 32u
/* AR9002 hardware descriptor, padded to 64 bytes to avoid 4K crossings.
 * Prepare while DMA disabled, consume only after verified DMA stop.
 * No recycling; physical execution requires an isolated backend. */
struct ar9287_rx_desc {
    uint32_t link,data,ctl0,ctl1,status[9],pad[3];
};
struct ar9287_rx_burst {
    uint32_t desc_phys,buf_phys[AR9287_RX_MAX];
    unsigned count;
};
struct ar9287_ap {
    uint8_t bssid[6],ssid[AR9287_SSID_MAX],ssid_len,channel,rssi,security,wpa2_psk_ccmp;
};
enum { AR9287_PRIVACY=1, AR9287_RSN=2, AR9287_WPA=4 };
/* Hardware combined RSSI is signed relative to noise. 0x80 is invalid
 * (ATH9K_RSSI_BAD); all negative raw values are conservatively unknown. */
static inline int ar9287_rssi_known(uint8_t raw){return raw<128u;}
struct ar9287_scan_result {
    struct ar9287_ap aps[AR9287_AP_MAX];
    unsigned count,accepted,dropped,full,saturated;
};
int ar9287_rx_prepare(struct ar9287_rx_burst *,struct ar9287_rx_desc *,
                     uint64_t desc_phys,const uint64_t *,unsigned count);
/* Frame contains its trailing FCS. No string interpretation of SSID bytes. */
int ar9287_beacon_parse(const uint8_t *,unsigned bytes,unsigned channel,
                        unsigned rssi,struct ar9287_ap *);
int ar9287_rx_collect(const struct ar9287_rx_burst *,const struct ar9287_rx_desc *,
                     const uint8_t *const *,unsigned channel,
                     struct ar9287_scan_result *);

/* Board-specific 20MHz calibration plan. Full values or masked read/modify/
 * write; consumed by the isolated, model-tested INI executor below.
 * Analog register writes require settling after write, not before. */
struct ar9287_reg_setting { uint16_t reg,delay_us; uint32_t mask,value; };
#define AR9287_BOARD_SETTINGS 24u
struct ar9287_board {
    unsigned valid,flags,rf_silent,rx_mask,tx_mask,open_loop,modal_version;
    uint16_t reg_domain[2],iq_factory[2];
    uint8_t pier[3];
    int8_t noise[2];
    struct ar9287_reg_setting settings[AR9287_BOARD_SETTINGS];
    unsigned count;
};
int ar9287_board_decode(const struct ar9287_rom *,struct ar9287_board *);
/* Offline 6 Mbps OFDM conducted-power ceiling, in half-dB units.
 * Requires a separately selected exact regulatory CTL group and EIRP
 * ceiling. Never grants active-channel permission or calibrates RF.
 * Single chain only; no extrapolation or missing CTL defaults.
 * Result is NOT a descriptor power field or a PHY register value. */
struct ar9287_ofdm_ceiling {
    unsigned mhz,chain,ctl_index,target_half_dbm,edge_half_dbm,
        conducted_limit_half_dbm,ceiling_half_dbm;
};
int ar9287_ofdm_ceiling(const struct ar9287_rom *,unsigned channel,
    unsigned chain,unsigned ctl_group,unsigned eirp_half_dbm,
    struct ar9287_ofdm_ceiling *);
/* Encoded legacy OFDM RATE1 (0x9934), RATE2 (0x9938) only.
 * No permission to transmit; not a complete power/ACK table. */
struct ar9287_ofdm_table {
    unsigned mhz,chain,ctl_index,ceiling[4];
    uint32_t rate1,rate2;
};
int ar9287_ofdm_table(const struct ar9287_rom *,unsigned channel,
    unsigned chain,unsigned ctl_group,unsigned eirp_half_dbm,
    struct ar9287_ofdm_table *);
/* Six encoded rate words for OFDM, CCK, and HT20 MCS0..7.
 * All three CTL modes required. Not HT40 or automatic-response power. */
struct ar9287_ht20_power_table {
    unsigned mhz,chain,ctl_group;
    uint32_t words[6];
};
int ar9287_ht20_power_table(const struct ar9287_rom *,unsigned channel,
    unsigned chain,unsigned ctl_group,unsigned eirp_half_dbm,
    struct ar9287_ht20_power_table *);
/* Factory open-loop reference snapshot. This is not a calibrated output
 * level: a physical backend still needs gain/error-estimator programming,
 * temperature compensation, channel permission and verified queue setup. */
struct ar9287_olpc_reference {
    unsigned mhz,chain,initial_pdadc,xpd_mask;
    int reference_half_dbm,table_offset_db,temp_slope,pal_slope;
};
int ar9287_olpc_reference(const struct ar9287_rom *,unsigned channel,
    unsigned chain,struct ar9287_olpc_reference *);

/* Sequence access for imported OpenBSD 2G20/common/RX gain tables.
 * No radio or DMA actions are performed by these functions. */
unsigned ar9287_ini_count(void);
int ar9287_ini_setting(unsigned,struct ar9287_reg_setting *);
/* Inactive 2G20 INI staging. The backend must certify verified reset/PLL,
 * exact AR9287 1.2 ownership, D0, BME off, interrupt isolation, halted PHY,
 * no RX/TX or pending DMA on EVERY safe() call.
 * flush() orders posted writes; delay_us() guarantees elapsed time.
 * isolate() verifies PCI-only isolation even after guard loss.
 * Success does not authorize activation, TX power, calibration or scanning. */
enum ar9287_ini_phase { AR_INI_PREFLIGHT=1,AR_INI_BLOCK,AR_INI_TABLE,
    AR_INI_HT20,AR_INI_BOARD,AR_INI_VERIFY,AR_INI_DONE };
struct ar9287_ini_trace {
    unsigned phase,index,reg,writes,overrides,skipped,isolated,quarantine;
    uint32_t observed;
};
struct ar9287_ini_io {
    void *ctx;
    int (*safe)(void *);
    int (*read)(void *,unsigned,uint32_t *);
    int (*write)(void *,unsigned,uint32_t);
    int (*flush)(void *);
    int (*delay_us)(void *,unsigned);
    int (*isolate)(void *);
};
int ar9287_ini_prepare(const struct ar9287_rom *,const struct ar9287_ini_io *,
                       struct ar9287_ini_trace *);
/* Inactive OLPC calibration staging, following verified INI setup.
 * Same isolation contract as INI, no physical caller or TX permission. */
int ar9287_olpc_stage(const struct ar9287_rom *,unsigned channel,
                      const struct ar9287_ini_io *,struct ar9287_ini_trace *);
/* Stage only the two legacy OFDM power words while PHY/DMA remain off.
 * Requires existing OLPC reference readback, same isolation contract.
 * Not sufficient for use of any transmit or automatic response queue. */
int ar9287_ofdm_stage(const struct ar9287_rom *,unsigned channel,unsigned chain,
    unsigned ctl_group,unsigned eirp_half_dbm,const struct ar9287_ini_io *,
    struct ar9287_ini_trace *);
/* Inactive whole 20MHz power table staging. No TX or auto-ACK grant. */
int ar9287_ht20_power_stage(const struct ar9287_rom *,unsigned channel,unsigned chain,
    unsigned ctl_group,unsigned eirp_half_dbm,const struct ar9287_ini_io *,
    struct ar9287_ini_trace *);
/* Inactive 44MHz 2.4GHz mixed-mode long-slot MAC timing for AR9287 1.2.
 * Requires exact baseline INI clock, latency and EIFS; no auto-ACK grant. */
int ar9287_mac_timing_stage(const struct ar9287_rom *,const struct ar9287_ini_io *,
                            struct ar9287_ini_trace *);
/* Inactive infrastructure station address, exact BSSID mask and AID.
 * Use AID 0 before association, 1..2007 only after verified response.
 * EEPROM station MAC is required. No RF, ACK or DMA activation. */
int ar9287_station_stage(const struct ar9287_rom *,const uint8_t bssid[6],unsigned aid,
    const struct ar9287_ini_io *,struct ar9287_ini_trace *);

/* Selected-peer inactive staging only. A successful stage is not a
 * transmit permit. Detail preserves the first failed hardware operation. */
enum ar9287_join_stage_phase {AR_JOIN_PREFLIGHT,AR_JOIN_TIMING,AR_JOIN_STATION,AR_JOIN_STAGED};
struct ar9287_join_stage_trace {
    enum ar9287_join_stage_phase phase;
    struct ar9287_ini_trace detail;
};
int ar9287_join_stage(const struct ar9287_rom *,const struct wpa2_join_peer *,
    const uint8_t *,unsigned,const struct ar9287_ini_io *,struct ar9287_join_stage_trace *);
/* Exact register/value allowlist for physical pre-association staging. */
int ar9287_join_write_allowed(const struct wpa2_join_peer *,unsigned,uint32_t,uint32_t);

/* One factory-reference bootstrap frame only. Explicit operator GB
 * selection, exact Acer world EEPROM profile, channels 1..11, chain 0,
 * World per-mode CTL intersection and a conservative 10 dBm EIRP ceiling. No
 * automatic country detection, no periodic traffic or reconnect grant.
 * Temperature compensation starts at zero for the FIRST frame (the
 * detector measures transmitted RF); subsequent frames need live samples. */
#define AR9287_FIRST_TX_SETTINGS 12u
struct ar9287_first_tx_power {
    unsigned channel,chain,power,count;
    struct ar9287_reg_setting settings[AR9287_FIRST_TX_SETTINGS];
};
enum ar9287_first_tx_gate { AR_FIRST_OK, AR_FIRST_REGION, AR_FIRST_BOARD,
    AR_FIRST_OLPC0, AR_FIRST_OLPC1, AR_FIRST_TEMP, AR_FIRST_CTL_OFDM,
    AR_FIRST_CTL_CCK, AR_FIRST_CTL_HT20, AR_FIRST_TARGET };
enum ar9287_first_tx_gate ar9287_first_tx_check(const struct ar9287_rom *,unsigned channel,
    unsigned confirmed_gb,struct ar9287_first_tx_power *);
int ar9287_first_tx_power(const struct ar9287_rom *,unsigned channel,
    unsigned confirmed_gb,struct ar9287_first_tx_power *);
int ar9287_first_tx_stage(const struct ar9287_first_tx_power *,
    const struct ar9287_ini_io *,struct ar9287_ini_trace *);
int ar9287_first_tx_write_allowed(const struct ar9287_first_tx_power *,
    unsigned,uint32_t,uint32_t);
/* Fresh, valid detector sample only; return masked signed 6-bit compensation.
 * The caller must establish sample freshness. Does not write hardware. */
int ar9287_olpc_temp(const struct ar9287_olpc_reference *,uint32_t detector,
                     unsigned fresh,uint32_t *field);
/* A changed valid detector field after verified TX and isolation is required.
 * Unchanged samples cannot establish freshness, even if in range. */
int ar9287_olpc_after_tx(const struct ar9287_olpc_reference *,uint32_t before,
    uint32_t after,unsigned completed,unsigned isolated,uint32_t *field);

/* Physical backend access allowlist for inactive staging only. */
int ar9287_ini_write_allowed(const struct ar9287_board *,unsigned);
int ar9287_pci_ini_prepare(const struct ar9287_rom *,struct ar9287_ini_trace *);
/* Read the board's RF-silent pin without changing GPIO configuration.
 * UNKNOWN and UNWIRED must never be interpreted as confirmation that
 * the Acer platform/firmware radio switch is enabled.
 * The callback must verify awake, idle ownership and no bus mastering.
 * A later scan executor must recheck radio state before/during RX. */
struct ar9287_radio_io {
    void *ctx;
    int (*safe)(void *);
    int (*read)(void *,unsigned,uint32_t *);
    int (*wait)(void *);
};
enum ar9287_radio_state ar9287_radio_sample(const struct ar9287_rom *,
    const struct ar9287_radio_io *,struct ar9287_radio_status *);
/* Offline candidate channel plan only; region/platform/RF/DMA execution
 * are intentionally not authorized by this structure. */
struct ar9287_survey {
    uint8_t channel[13];
    uint16_t mhz[13],regulatory[2];
    unsigned count,board_valid;
    enum ar9287_radio_state radio;
};
int ar9287_survey_plan(const struct ar9287_rom *,struct ar9287_survey *);
/* Exact Acer world-domain profile, passive reception ONLY. Never grants TX. */
unsigned ar9287_passive_mask(const struct ar9287_rom *);
/* AR9287 revision 2, 2.4GHz HT20 only. Channel plan does not authorize
 * radio activity. Values are masked words for SYNTH, TIMING3, HALFGI. */
struct ar9287_channel {
    unsigned channel,mhz,rx_mask;
    uint32_t synth,timing3,halfgi;
};
int ar9287_channel_plan(const struct ar9287_rom *,unsigned,struct ar9287_channel *);
/* Inactive AR9287 1.2 MAC reset and 2.4GHz clock preparation.
 * This does not activate PHY, run the INI tables, authorize RF or DMA.
 * safe() proves exact idle-exclusive PCI ownership, BME off, IRQ isolation
 * and no pending PCIe traffic; idle() is called before/after reset only.
 * wait() guarantees >=100 us, bounded. isolate() is PCI-only verification.
 * Failure after writes is terminal for this boot. */
enum ar9287_reset_phase { AR_PREP_PREFLIGHT=1, AR_PREP_WAKE, AR_PREP_AHB,
    AR_PREP_MAC_ASSERT, AR_PREP_MAC_RELEASE, AR_PREP_PLL, AR_PREP_FINAL,
    AR_PREP_DONE, AR_PREP_PCI, AR_PREP_RADIO };
struct ar9287_reset_trace {
    unsigned phase,reg,isolated,quarantine;
    uint32_t observed;
};
struct ar9287_reset_io {
    void *ctx;
    int (*safe)(void *);
    int (*idle)(void *);
    int (*read)(void *,unsigned,uint32_t *);
    int (*write)(void *,unsigned,uint32_t);
    int (*wait)(void *);
    int (*isolate)(void *);
};
int ar9287_reset_prepare(const struct ar9287_reset_io *,struct ar9287_reset_trace *);
int ar9287_pci_reset_prepare(const struct ar9287_rom *,struct ar9287_reset_trace *);
/* AR9287 2G20 spur plan from the five unsigned EEPROM
 * frequency words (tenths of MHz above 2300; 0x8000 terminator). */
struct ar9287_spur_plan {
    int offset_mhz;
    unsigned enabled;
    uint32_t timing11,pilot[4],viterbi[8];
};
int ar9287_spur_plan(const struct ar9287_rom *,unsigned,struct ar9287_spur_plan *);
/* Receiver PHY tuning/calibration. Hot path requires active PHY and
 * preconfigured spur; cold probe requires inactive PHY and stages spur
 * and synthesis BEFORE activation, then stops it before publishing.
 * prepared() certifies reset, PLL, INI and validated board/chain settings
 * with PCU blocked and TX/rate-generation disabled. Neither operation
 * implements TX power, NF history/loading or live scan.
 * safe() must freshly certify exact SREV 0x001812ff, exclusive ownership,
 * D0, interrupts isolated, BME off, no outstanding DMA, platform RF-on,
 * regulatory permission for the channel and no autonomous TX.
 * delay_us must be bounded, measured microsecond delay, not a CPU loop.
 * isolate() is independent PCI BME-off verification, usable on guard loss;
 * it must never touch MMIO. Physical cold probe may only be called by
 * a separately verified regulatory policy; no default authorization. */
struct ar9287_phy_io {
    void *ctx;
    int (*safe)(void *,unsigned);
    int (*prepared)(void *,const struct ar9287_channel *);
    int (*read)(void *,unsigned,uint32_t *);
    int (*write)(void *,unsigned,uint32_t);
    int (*delay_us)(void *,unsigned);
    int (*isolate)(void *);
};
enum ar9287_phy_phase {
    AR_PHY_PREFLIGHT=1,AR_PHY_RF_BUS,AR_PHY_TUNE,AR_PHY_RELEASE,
    AR_PHY_SLOPE,AR_PHY_AGC,AR_PHY_NF,AR_PHY_IQ,AR_PHY_DONE,
    AR_PHY_SPUR,AR_PHY_ACTIVATE,AR_PHY_DEACTIVATE,AR_PHY_RECEIVE,AR_PHY_TRANSMIT
};
struct ar9287_phy_trace {
    unsigned phase,reg,rf_released,isolated,quarantine,phy_inactive,rx_verified;
    uint32_t observed;
};
struct ar9287_phy_result {
    struct ar9287_channel channel;
    int16_t noise[2];
    uint16_t iq[2];
    unsigned agc_done,nf_done,iq_done,iq_factory; /* measured vs verified EEPROM correction */
};
/* Output remains unchanged on failure. Success is a model-tested
 * calibration snapshot, NOT permission to start DMA or enable RF/TX. */
int ar9287_phy_run(const struct ar9287_rom *,unsigned,const struct ar9287_phy_io *,
                   struct ar9287_phy_result *,struct ar9287_phy_trace *);
/* No result published until PHY deactivation and PCI isolation verified.
 * A snapshot from this probe does not authorize a later DMA session. */
int ar9287_phy_cold_probe(const struct ar9287_rom *,unsigned,const struct ar9287_phy_io *,
                          struct ar9287_phy_result *,struct ar9287_phy_trace *);
/* Cold activation with factory receive IQ and measured AGC/NF.
 * Callback is invoked only while PHY is active and TX chain/DMA blocked.
 * It must independently verify staged TX power and return with PHY
 * inactive, auto TX blocked and BME off; failure preserves quarantine.
 * Factory receive IQ is NOT a transmit-power calibration. */
typedef int (*ar9287_first_tx_action)(void *,const struct ar9287_phy_result *);
int ar9287_phy_first_tx(const struct ar9287_rom *,unsigned,
    const struct ar9287_phy_io *,ar9287_first_tx_action,void *,
    struct ar9287_phy_result *,struct ar9287_phy_trace *);
/* Caller must supply a separately verified passive regional/board
 * channel mask, not merely EEPROM candidate channels. No UI caller yet. */
int ar9287_pci_phy_probe(const struct ar9287_rom *,unsigned,unsigned,
                         struct ar9287_phy_result *,struct ar9287_phy_trace *);
/* RX-only execution contract.
 * guard must freshly certify exclusive AR9287 ownership, D0, interrupt
 * isolation, expected PCI BME, calibrated 20 MHz channel, platform RF-on
 * and regulatory authorization. It also certifies no autonomous TX
 * (including firmware, beacon, timers and PHY test modes).
 * arena must prove exclusive pinned CPU/DMA mappings, coherent memory and
 * isolation from other devices. set_master must verify PCI readback;
 * disabling must remain available even when guard fails. drained must
 * independently prove DMA quiescence; wait is a bounded delay (>=1 ms).
 * All callbacks return 1 on success. Caller retains/quarantines the
 * entire arena after failure, even when PCI isolation succeeds. */
struct ar9287_rx_io {
    void *ctx;
    int (*guard)(void *,unsigned,int);
    int (*read)(void *,unsigned,uint32_t *);
    int (*write)(void *,unsigned,uint32_t);
    int (*set_master)(void *,int);
    int (*drained)(void *);
    int (*arena)(void *,const struct ar9287_rx_burst *,
                 const struct ar9287_rx_desc *,const uint8_t *const *);
    int (*wait)(void *);
};
enum ar9287_rx_phase {
    AR_RX_PREFLIGHT=1,AR_RX_STAGE,AR_RX_START,AR_RX_DWELL,
    AR_RX_STOP,AR_RX_ISOLATE,AR_RX_COLLECT,AR_RX_DONE
};
struct ar9287_rx_trace {
    unsigned phase,reg;
    uint32_t observed;
    unsigned isolated,stopped,quarantine;
    uint32_t rx_dp;
    unsigned rx_dp_valid,early_stop;
};
/* Copy one FCS-verified protected data MPDU without FCS after verified
 * stop, PCI isolation, cache synchronization and drain. Caller owns
 * trace/arena provenance and must independently certify current peer,
 * channel, generation and raw (hardware crypto bypass) capture.
 * -1 corrupt/unowned arena, 0 no acceptable packet, positive bytes.
 * Does not verify CCMP or authorize a link. Passive scanning unchanged. */
int ar9287_rx_copy_protected(const struct ar9287_rx_burst *,const struct ar9287_rx_desc *,
    const uint8_t *const *,const struct ar9287_rx_trace *,unsigned,
    const uint8_t station[6],const uint8_t bssid[6],uint8_t *,unsigned);
/* Same ownership requirements as protected copy. Returns the exact
 * FCS-bearing selected-peer frame needed by WPA2 join/EAPOL.
 * Caller certifies fresh current-generation RX, correct channel and
 * disabled hardware decryption. Never use cached passive scan data.
 * Only beacon, auth response, assoc response or FromDS EAPOL accepted. */
enum ar9287_handshake_rx { AR_RX_BEACON,AR_RX_AUTH,AR_RX_ASSOC,AR_RX_EAPOL };
int ar9287_rx_copy_handshake(const struct ar9287_rx_burst *,const struct ar9287_rx_desc *,
    const uint8_t *const *,const struct ar9287_rx_trace *,unsigned,
    const uint8_t station[6],const uint8_t bssid[6],enum ar9287_handshake_rx,
    uint8_t *,unsigned);
/* Find a peer's open-system authentication response in a stopped RX
 * chain. -1 corrupt/conflicting, 0 none, 1 response (status may reject).
 * This is not proof of WPA2 association or authenticated identity. */
int ar9287_rx_auth_status(const struct ar9287_rx_burst *,const struct ar9287_rx_desc *,
    const uint8_t *const *,const struct ar9287_rx_trace *,const uint8_t station[6],
    const uint8_t bssid[6],unsigned *status);
/* Select exact join-compatible beacon only after the complete cold RX
 * session and PHY shutdown. Output zero on failure, no cached SSIDs.
 * Caller certifies the arena and trace are from this same generation. */
int ar9287_rx_select_beacon(const struct ar9287_rx_burst *,const struct ar9287_rx_desc *,
    const uint8_t *const *,const struct ar9287_phy_trace *,const struct ar9287_rx_trace *,
    const struct ar9287_phy_result *,const struct wpa2_join_peer *,uint8_t *,unsigned);
struct ar9287_fresh_beacon {
    uint64_t generation,captured_ticks; /* conservative earliest capture time */
    struct wpa2_join_peer peer;
    unsigned bytes;
    uint8_t frame[WPA2_JOIN_FRAME_MAX];
};
/* One new passive selected-peer capture after a completed isolated
 * survey, using a separate pinned arena, followed by isolated station
 * and timing staging. No transmit permission.
 * Caller owns software radio enable and current generation. The
 * active backend must independently check
 * age, peer, generation, ownership and active regulatory permission. */
int ar9287_pci_fresh_beacon(const struct ar9287_rom *,const struct wpa2_join_peer *,
    uint64_t,struct ar9287_fresh_beacon *,struct ar9287_phy_trace *,struct ar9287_rx_trace *,
    struct ar9287_join_stage_trace *);
/* One finite burst, 1..500 ms. Only publish results after verified stop,
 * PCI bus mastering disabled, drain and descriptor validation.
 * No reuse, TX, association or frequency programming. */
int ar9287_rx_run(const struct ar9287_rx_io *,const struct ar9287_rx_burst *,
                  const struct ar9287_rx_desc *,const uint8_t *const *,
                  unsigned channel,unsigned dwell_ms,struct ar9287_scan_result *,
                  struct ar9287_rx_trace *);
/* Atomic cold-calibrate / RX / deactivate transaction. No packets are
 * published if any step fails; diagnostic trace remains available. */
int ar9287_phy_rx_session(const struct ar9287_rom *,unsigned,const struct ar9287_phy_io *,
    const struct ar9287_rx_io *,const struct ar9287_rx_burst *,const struct ar9287_rx_desc *,
    const uint8_t *const *,unsigned,struct ar9287_phy_result *,struct ar9287_phy_trace *,
    struct ar9287_scan_result *,struct ar9287_rx_trace *);
/* Physical one-channel passive session; caller must supply independent
 * regional/board authorization. One fresh pinned arena per channel. */
int ar9287_pci_receive(const struct ar9287_rom *,unsigned,unsigned,struct ar9287_phy_result *,
    struct ar9287_phy_trace *,struct ar9287_scan_result *,struct ar9287_rx_trace *);
/* Multi-channel publication boundary for a live passive backend.
 * The mask is supplied by a separately verified regulatory policy, NOT
 * derived from calibration or the cached GPIO sample. A successful PHY
 * and RX trace from the same channel/session with PHY inactive is mandatory. Caller owns
 * fresh arenas, physical isolation and final shutdown. This helper does
 * not perform hardware actions or authorize RF. No partial publication. */
struct ar9287_scan_series {
    unsigned requested,completed,failed,rx_mask;
    uint16_t iq_factory[2];
    struct ar9287_scan_result cache;
};
int ar9287_series_begin(const struct ar9287_rom *,unsigned authorized_mask,
                        struct ar9287_scan_series *);
int ar9287_series_record(struct ar9287_scan_series *,unsigned channel,
    const struct ar9287_phy_result *,const struct ar9287_phy_trace *,
    const struct ar9287_scan_result *,const struct ar9287_rx_trace *);
void ar9287_series_abort(struct ar9287_scan_series *);
int ar9287_series_publish(const struct ar9287_scan_series *,struct ar9287_scan_result *);
typedef int (*ar9287_channel_receiver)(void *,const struct ar9287_rom *,unsigned,unsigned,
    struct ar9287_phy_result *,struct ar9287_phy_trace *,struct ar9287_scan_result *,struct ar9287_rx_trace *);
enum ar9287_campaign_state { AR_CAMPAIGN_IDLE,AR_CAMPAIGN_RUNNING,AR_CAMPAIGN_DONE,AR_CAMPAIGN_FAILED };
struct ar9287_campaign {
    struct ar9287_scan_series series;
    enum ar9287_campaign_state state;
    unsigned channel,attempted;
    struct ar9287_phy_trace phy;
    struct ar9287_rx_trace rx;
};
int ar9287_campaign_start(const struct ar9287_rom *,struct ar9287_campaign *);
enum ar9287_campaign_state ar9287_campaign_step(const struct ar9287_rom *,struct ar9287_campaign *,
    ar9287_channel_receiver,void *);
void ar9287_campaign_cancel(struct ar9287_campaign *);
void ar9287_pci_survey_end(void);
#endif

