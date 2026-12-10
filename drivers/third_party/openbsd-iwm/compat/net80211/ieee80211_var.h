#pragma once
#include "../iwm_atto_compat.h"
#include "../net/if.h"

enum ieee80211_state { IEEE80211_S_INIT=0, IEEE80211_S_SCAN=1, IEEE80211_S_AUTH=2, IEEE80211_S_ASSOC=3, IEEE80211_S_RUN=5 };

struct ieee80211_frame { uint8_t i_fc[2]; uint8_t i_dur[2]; uint8_t i_addr1[6]; uint8_t i_addr2[6]; uint8_t i_addr3[6]; uint8_t i_seq[2]; } __packed;
struct ieee80211_frame_addr4 { uint8_t i_fc[2]; uint8_t i_dur[2]; uint8_t i_addr1[6]; uint8_t i_addr2[6]; uint8_t i_addr3[6]; uint8_t i_seq[2]; uint8_t i_addr4[6]; } __packed;
struct ieee80211_radiotap_header { uint8_t it_version; uint8_t it_pad; uint16_t it_len; uint32_t it_present; } __packed;
struct ieee80211_rxinfo { int rxi_flags; int rxi_rssi; int rxi_chan; int rxi_rate; uint32_t rxi_tstamp; int rxi_chantype; int rxi_mcs; int rxi_nss; };
struct ieee80211_key { int k_cipher; int k_id; int k_rsc[16]; uint64_t k_tsc; int k_len; uint8_t k_key[32]; int k_flags; };
struct ieee80211_amrr { int dummy; };
struct ieee80211_amrr_node { int amn_retrycnt; int amn_txcnt; int amn_success; int amn_success_threshold; int amn_recovery; };
struct ieee80211_ra_node { int dummy; };
struct ieee80211_ra_vht_node { int dummy; };
struct ieee80211_node_switch_bss_arg { int dummy; };
struct ieee80211_rateset { uint8_t rs_nrates; uint8_t rs_rates[16]; };
struct ieee80211_channel { int ic_freq; int ic_flags; };
struct ieee80211_tx_ba { int ba_state; int ba_timeout_val; uint16_t ba_winstart; uint16_t ba_winend; uint16_t ba_winsize; int ba_token; };
struct ieee80211_node {
  uint8_t ni_macaddr[6]; uint8_t ni_bssid[6]; int ni_state; int ni_flags; int ni_txmcs; int ni_vht_ss;
  struct ieee80211_key ni_pairwise_key; struct ieee80211_ra_node *ni_ra;
  struct ieee80211_channel *ni_chan; int ni_intval; int ni_txrate; int ni_rsn_supp_state; int ni_rsncaps;
  struct ieee80211_tx_ba ni_tx_ba[8];
  int ni_rxmcs; int ni_dtimperiod; int ni_unref_arg; void (*ni_unref_cb)(void *); struct ieee80211com *ni_ic; int ni_htop0; struct ieee80211_rateset ni_rates;
};
struct ieee80211com {
  struct ifnet *ic_ifp; struct ifnet ic_if;
  int ic_if_flags; uint8_t ic_macaddr[6]; uint8_t ic_myaddr[6];
  void *ic_softc; int ic_opmode; int ic_state; int ic_flags; int ic_xflags; int ic_caps; int ic_htcaps; int ic_vhtcaps;
  int ic_curmode; int ic_fixed_rate; int ic_fixed_mcs; int ic_max_rssi; int ic_protmode; int ic_userflags; int ic_def_txkey;
  uint8_t ic_des_essid[32]; int ic_des_esslen;
  struct ieee80211_channel *ic_ibss_chan; struct ieee80211_channel *ic_curchan; struct ieee80211_channel *ic_bsschan;
  struct ieee80211_channel ic_channels[256]; struct ieee80211_rateset ic_sup_rates[8];
  struct ieee80211_node *ic_bss; struct { unsigned int is_ccmp_dec_errs; unsigned int is_rx_tooshort; unsigned int is_rx_wrongbss; unsigned int is_rx_nowds; unsigned int is_ht_rx_ba_no_buf; unsigned int is_ccmp_replays; unsigned int is_rx_dup; unsigned int is_rx_decap; } ic_stats;
  int (*ic_newstate)(struct ieee80211com *, enum ieee80211_state, int);
  int ic_vht_rxmcs; int ic_mcs[16];
  uint8_t ic_bssid_scan[6];
  uint8_t ic_sup_mcs[16]; int ic_len_rsn_ie; uint8_t ic_rsn_ie[256];
  int ic_tkip_micfail; int ic_bss_id_dummy; struct ieee80211_node *ic_bss_node;
  struct ieee80211_key ic_nw_keys[4]; struct ieee80211_key ic_group_key;
};
#define IEEE80211_S_SCAN 1
#define IEEE80211_S_AUTH 2
#define IEEE80211_S_ASSOC 3
#define IEEE80211_M_STA 1
#define IEEE80211_FC0_SUBTYPE_MASK 0xf0
#define IEEE80211_FC0_TYPE_DATA 0x08
#define IEEE80211_FC0_TYPE_MGT 0x00
#define IEEE80211_FC0_SUBTYPE_QOS 0x80
#define IEEE80211_QOS_TXOP 0x00ff
#define IEEE80211_QOS_AMSDU 0x0080
#define IEEE80211_FC1_DIR_TODS 0x01
#define IEEE80211_FC1_PROTECTED 0x40
#define IEEE80211_SCTL_SEQ 0xfff0
#define IEEE80211_CIPHER_CCMP 0
#define IEEE80211_RXI_HWDEC 1
#define IEEE80211_CHAN_MAX 256
#define IEEE80211_RATE_VAL 0x7f
#define IEEE80211_BA_MAX_WINSZ 64
#define IEEE80211_HTCAP_SGI20 0
#define IEEE80211_HTCAP_SGI40 0
#define IEEE80211_VHTCAP_RXSTBC_SS1 0
#define IEEE80211_VHTCAP_RXSTBC_MASK 0
#define IEEE80211_VHTCAP_SHORT_GI_80 0
#define IEEE80211_NODE_HT 0
#define IEEE80211_NODE_QOS 0
#define IEEE80211_NODE_HT_SGI20 0
#define IEEE80211_NODE_HT_SGI40 0
#define IEEE80211_NODE_VHT_SGI80 0
#define IEEE80211_PRIV(x, u, a, b) {0}
static inline int ieee80211_chan2ieee(struct ieee80211com *ic, struct ieee80211_channel *c){ (void)ic; (void)c; return 0; }
static inline struct ieee80211_node *ieee80211_find_rxnode(struct ieee80211com *ic, struct ieee80211_frame *wh){ (void)ic; (void)wh; return NULL; }
static inline void ieee80211_release_node(struct ieee80211com *ic, struct ieee80211_node *ni){ (void)ic; (void)ni; }
static inline void ieee80211_inputm(struct ifnet *ifp, struct mbuf *m, struct ieee80211_node *ni, struct ieee80211_rxinfo *rxi, struct mbuf_list *ml){ (void)ifp; (void)m; (void)ni; (void)rxi; (void)ml; }
static inline int ieee80211_media_change(struct ifnet *ifp){ (void)ifp; return 0; }
static inline void ieee80211_watchdog(struct ifnet *ifp){ (void)ifp; }
static inline int ieee80211_ioctl(struct ifnet *ifp, unsigned long cmd, void *data){ (void)ifp; (void)cmd; (void)data; return 0; }
static inline int ieee80211_announce_channels(struct ieee80211com *ic, int a, int b){ (void)ic; (void)a; (void)b; return 0; }
static inline void ieee80211_ifattach(struct ifnet *ifp){ (void)ifp; }
static inline void ieee80211_ifdetach(struct ifnet *ifp){ (void)ifp; }
static inline void ieee80211_rtm_80211info_task(void *arg){ (void)arg; }
static inline void ieee80211_ra_node_init(struct ieee80211_ra_node *rn){ (void)rn; }
static inline void ieee80211_ra_vht_node_init(struct ieee80211_ra_vht_node *rn){ (void)rn; }
static inline void ieee80211_amrr_node_init(struct ieee80211_amrr_node *amn){ (void)amn; }

#ifndef IEEE80211_M_MONITOR
#define IEEE80211_M_MONITOR 2
#define IEEE80211_M_STA 1
#define IEEE80211_M_IBSS 0
#endif
#ifndef IEEE80211_NODE_VHT
#define IEEE80211_NODE_VHT 0x1000
#define IEEE80211_NODE_HT 0x0800
#endif
#ifndef IEEE80211_VHTOP0_CHAN_WIDTH_HT
#define IEEE80211_VHTOP0_CHAN_WIDTH_HT 0
#define IEEE80211_VHTOP0_CHAN_WIDTH_80 1
#define IEEE80211_HTOP0_SCO_SCN 0
#define IEEE80211_HTOP0_SCO_SCA 1
#define IEEE80211_HTOP0_SCO_SCB 3
#endif
#ifndef IEEE80211_FC0_TYPE_CTL
#define IEEE80211_FC0_TYPE_CTL 0x04
#define IEEE80211_FC0_TYPE_MASK 0x0c
#define IEEE80211_FC0_SUBTYPE_NODATA 0x40
#define IEEE80211_FC0_SUBTYPE_ACTION 0xd0
#endif
#ifndef IEEE80211_KEY_GROUP
#define IEEE80211_KEY_GROUP 0x04
#endif
#ifndef IEEE80211_CHAN_2GHZ
#define IEEE80211_CHAN_2GHZ 0x0080
#define IEEE80211_CHAN_5GHZ 0x0100
#endif
#ifndef IEEE80211_QOS_TID
#define IEEE80211_QOS_TID 0x000f
#endif
#ifndef IEEE80211_RATE_SIZE
#define IEEE80211_RATE_SIZE 8
#endif
#ifndef IEEE80211_NODE_MFP
#define IEEE80211_NODE_MFP 0x2000
#endif
#ifndef IEEE80211_MODE_11A
#define IEEE80211_MODE_11A 0
#define IEEE80211_MODE_11B 1
#define IEEE80211_MODE_11G 2
#define IEEE80211_MODE_11N 3
#define IEEE80211_MODE_11AC 4
#endif
#ifndef IEEE80211_ELEMID_SSID
#define IEEE80211_ELEMID_SSID 0
#define IEEE80211_ELEMID_RATES 1
#define IEEE80211_ELEMID_XRATES 50
#endif
#ifndef IEEE80211_AUTH_ALG_OPEN
#define IEEE80211_AUTH_ALG_OPEN 0
#endif
#define IEEE80211_RSNIE_MAXLEN 256
#define IEEE80211_WPAIE_MAXLEN 256
#ifndef IEEE80211_NWID_LEN
#define IEEE80211_NWID_LEN 32
#endif

static inline int ieee80211_node_supports_ht_chan40(const struct ieee80211_node *ni){ (void)ni; return 0; }
static inline int ieee80211_node_supports_vht_chan80(const struct ieee80211_node *ni){ (void)ni; return 0; }
static inline int ieee80211_node_supports_vht_chan160(const struct ieee80211_node *ni){ (void)ni; return 0; }
static inline int ieee80211_match_ssid(const struct ieee80211_node *ni, const uint8_t *ssid, int len){ (void)ni; (void)ssid; (void)len; return 1; }
static inline void ieee80211_ra_add_stats_ht(struct ieee80211_ra_node *rn, void *a, int b, int c, int d){ (void)rn;(void)a;(void)b;(void)c;(void)d; }
static inline void ieee80211_ra_vht_add_stats(void *rn, void *a, int b, int c, int d){ (void)rn;(void)a;(void)b;(void)c;(void)d; }
static inline void ieee80211_addba_req_refuse(struct ieee80211com *ic, struct ieee80211_node *ni, int tid){ (void)ic;(void)ni;(void)tid; }
static inline int ieee80211_has_qos(const struct ieee80211_frame *wh){ (void)wh; return 0; }
static inline void ieee80211_rtm_newstate(void *ic, int state){ (void)ic; (void)state; }

#ifndef IEEE80211_VHT_MCS_SS_NOT_SUPP
#define IEEE80211_VHT_MCS_SS_NOT_SUPP 3
#endif
#ifndef IEEE80211_STATUS_UNSPECIFIED
#define IEEE80211_STATUS_UNSPECIFIED 1
#define IEEE80211_STATUS_SUCCESS 0
#endif
#ifndef IEEE80211_RXI_HWDEC_SAME_PN
#define IEEE80211_RXI_HWDEC_SAME_PN 2
#endif
#ifndef IEEE80211_HTOP0_SCO_MASK
#define IEEE80211_HTOP0_SCO_MASK 0x03
#endif
#ifndef IEEE80211_F_USEPROT
#define IEEE80211_F_USEPROT 0x01
#define IEEE80211_F_RSNON 0x02
#define IEEE80211_F_PSK 0x04
#endif
#ifndef IEEE80211_FC0_SUBTYPE_BAR
#define IEEE80211_FC0_SUBTYPE_BAR 0x80
#endif
#ifndef IEEE80211_CHAN_40MHZ
#define IEEE80211_CHAN_40MHZ 0x0200
#endif
#ifndef IEEE80211_CCMP_HDRLEN
#define IEEE80211_CCMP_HDRLEN 8
#endif
#ifndef IEEE80211_BA_AGREED
#define IEEE80211_BA_AGREED 2
#define IEEE80211_BA_REQUESTED 1
#define IEEE80211_BA_INIT 0
#endif
#ifndef IEEE80211_EDCA_NUM_AC
#define IEEE80211_EDCA_NUM_AC 4
#endif
#ifndef EDCA_AC_BE
#define EDCA_AC_BK 0
#define EDCA_AC_BE 1
#define EDCA_AC_VI 2
#define EDCA_AC_VO 3
#endif
#ifndef IEEE80211_HTCAP_SGI40
#define IEEE80211_HTCAP_SGI40 0x0040
#define IEEE80211_HTCAP_SGI20 0x0020
#endif
#define IEEE80211_IS_CHAN_2GHZ(c) (1)
#define IEEE80211_IS_CHAN_5GHZ(c) (0)
#define IEEE80211_CHAN_80MHZ_ALLOWED(c) (0)
#define IEEE80211_CHAN_40MHZ_ALLOWED(c) (0)
static inline int ieee80211_get_qos(void *wh){ (void)wh; return 0; }
static inline int ieee80211_has_qos(const void *wh){ (void)wh; return 0; }
struct ieee80211_rx_ba { int ba_state; int ba_timeout_val; int ba_gapwait; uint64_t ba_buf; uint16_t ba_winstart; uint16_t ba_winend; };
struct ieee80211_edca_ac_params { int ac_ecwmin; int ac_ecwmax; int ac_aifsn; int ac_txoplimit; int ac_acm; };
struct ieee80211_frame_cts { uint8_t f[10]; } __packed;
struct ieee80211_qosframe_addr4 { uint8_t f[32]; } __packed;
static inline void ifq_clr_oactive(struct ifq *q){(void)q;}

#ifndef IEEE80211_SEQ_SEQ_SHIFT
#define IEEE80211_SEQ_SEQ_SHIFT 4
#endif
#ifndef IEEE80211_RXI_SAME_SEQ
#define IEEE80211_RXI_SAME_SEQ 0x10
#endif
#ifndef IEEE80211_RATE_BASIC
#define IEEE80211_RATE_BASIC 0x80
#endif
#ifndef IEEE80211_VHT_MCS_0_9
#define IEEE80211_VHT_MCS_0_9 0
#endif
#ifndef IEEE80211_VHTCAP_MAX_AMPDU_LEN_SHIFT
#define IEEE80211_VHTCAP_MAX_AMPDU_LEN_SHIFT 23
#endif
#ifndef IEEE80211_DUR_TU
#define IEEE80211_DUR_TU 1024
#endif
#ifndef IEEE80211_AMPDU_PARAM_SS_4
#define IEEE80211_AMPDU_PARAM_SS_4 0
#endif
#ifndef IEEE80211_F_TX_MGMT_ONLY
#define IEEE80211_F_TX_MGMT_ONLY 0
#endif
#ifndef IEEE80211_FC0_SUBTYPE_PROBE_REQ
#define IEEE80211_FC0_SUBTYPE_PROBE_REQ 0x40
#endif
#ifndef IEEE80211_WEP_EXTIV
#define IEEE80211_WEP_EXTIV 0x20
#endif
#ifndef IEEE80211_RADIOTAP_F_SHORTPRE
#define IEEE80211_RADIOTAP_F_SHORTPRE 0x02
#endif
#ifndef IEEE80211_HTCAP_AMSDU7935
#define IEEE80211_HTCAP_AMSDU7935 0
#endif
#ifndef IEEE80211_AID_SET
#define IEEE80211_AID_SET 1
#endif
#ifndef IEEE80211_AID_CLR
#define IEEE80211_AID_CLR 0
#endif
extern const char * const ieee80211_state_name[6];
static inline void ieee80211_ra_use_ht_sgi(struct ieee80211_node *ni, int *sgi){ (void)ni; if(sgi)*sgi=0; }
static inline void ieee80211_ra_vht_use_sgi(struct ieee80211_node *ni, int *sgi){ (void)ni; if(sgi)*sgi=0; }
static inline void ieee80211_output_ba_move_window(void *ba, void *ba_start, uint16_t ssn, int *frames){ (void)ba;(void)ba_start;(void)ssn; if(frames)*frames=0; }
static inline int ieee80211_min_basic_rate(struct ieee80211com *ic, struct ieee80211_node *ni){ (void)ic;(void)ni; return 2; }
static inline int ieee80211_mhz2ieee(int mhz, int flags){ (void)mhz;(void)flags; return 1; }
static inline int ieee80211_get_hdrlen(const void *wh){ (void)wh; return 24; }
static inline void ieee80211_addba_resp_refuse(struct ieee80211com *ic, struct ieee80211_node *ni, uint8_t tid, uint8_t status){ (void)ic;(void)ni;(void)tid;(void)status; }
static inline void ieee80211_addba_req_accept(struct ieee80211com *ic, struct ieee80211_node *ni, uint8_t tid){ (void)ic;(void)ni;(void)tid; }
static inline void ieee80211_ba_del(struct ieee80211_node *ni){ (void)ni; }
static inline void ieee80211_deauth(struct ifnet *ifp, int reason){ (void)ifp;(void)reason; }
static inline int ieee80211_media_status(struct ifnet *ifp, struct ifmediareq *imr){ (void)ifp;(void)imr; return 0; }
static inline void ieee80211_start(struct ifnet *ifp){ (void)ifp; }
static inline void ieee80211_set_link_state(struct ieee80211com *ic, int link){ (void)ic;(void)link; }
static inline void ieee80211_amrr_choose(struct ieee80211_amrr *amrr, struct ieee80211_node *ni, struct ieee80211_amrr_node *amn){ (void)amrr;(void)ni;(void)amn; }
static inline uint8_t *ieee80211_add_ssid(uint8_t *frm, const uint8_t *ssid, int len){ (void)ssid;(void)len; return frm; }
static inline uint8_t *ieee80211_add_xrates(uint8_t *frm, const struct ieee80211_rateset *rs){ (void)rs; return frm; }
static inline uint8_t *ieee80211_add_rsn_body(uint8_t *frm, struct ieee80211com *ic, struct ieee80211_node *ni, int isassoc){ (void)ic;(void)ni;(void)isassoc; return frm; }
static inline int ieee80211_get_rsn_ie(struct ieee80211com *ic, void *ni, int akm){ (void)ic;(void)ni;(void)akm; return 0; }
static inline int ieee80211_add_wpa_ie(struct ieee80211com *ic, struct ieee80211_node *ni, uint8_t *frm){ (void)ic;(void)ni; return (int)(frm-frm); }
static inline int ieee80211_node_needs_auth(struct ieee80211com *ic, struct ieee80211_node *ni){ (void)ic;(void)ni; return 0; }
static inline struct ieee80211_node *ieee80211_node_next(struct ieee80211com *ic, struct ieee80211_node *ni){ (void)ic;(void)ni; return NULL; }
static inline void ieee80211_iterate_nodes(struct ieee80211com *ic, void (*f)(void*,struct ieee80211_node*), void *arg){ (void)ic;(void)f;(void)arg; }
static inline void ieee80211_node_unref(struct ieee80211com *ic, struct ieee80211_node *ni){ (void)ic;(void)ni; }
static inline void ieee80211_node_set_chan(struct ieee80211com *ic, struct ieee80211_node *ni, struct ieee80211_channel *c){ (void)ic;(void)ni;(void)c; }
static inline struct ieee80211_node *ieee80211_find_node(struct ieee80211com *ic, const uint8_t *mac){ (void)ic;(void)mac; return NULL; }
static inline void ieee80211_count_longslotsta(void *ic, void *ni, int arg){ (void)ic;(void)ni;(void)arg; }
struct ifmediareq { int ifm_active; int ifm_cur; int ifm_status; int ifm_count; };
