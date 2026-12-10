#pragma once
#include "../iwm_atto_compat.h"
#include "../net/if.h"

enum ieee80211_state { IEEE80211_S_INIT=0, IEEE80211_S_SCAN=1, IEEE80211_S_AUTH=2, IEEE80211_S_ASSOC=3, IEEE80211_S_RUN=5 };

struct ieee80211_frame { uint8_t i_fc[2]; uint8_t i_dur[2]; uint8_t i_addr1[6]; uint8_t i_addr2[6]; uint8_t i_addr3[6]; uint8_t i_seq[2]; } __packed;
struct ieee80211_radiotap_header { uint8_t it_version; uint8_t it_pad; uint16_t it_len; uint32_t it_present; } __packed;
struct ieee80211_rxinfo { int rxi_flags; int rxi_rssi; int rxi_chan; int rxi_rate; };
struct ieee80211_key { int k_cipher; int k_id; int k_rsc[1]; };
struct ieee80211_amrr { int dummy; };
struct ieee80211_amrr_node { int dummy; };
struct ieee80211_ra_node { int dummy; };
struct ieee80211_ra_vht_node { int dummy; };
struct ieee80211_node_switch_bss_arg { int dummy; };
struct ieee80211_rateset { uint8_t rs_nrates; uint8_t rs_rates[16]; };
struct ieee80211_channel { int ic_freq; int ic_flags; };
struct ieee80211_node { uint8_t ni_macaddr[6]; int ni_state; int ni_flags; int ni_txmcs; int ni_vht_ss; struct ieee80211_key ni_pairwise_key; struct ieee80211_ra_node *ni_ra; };
struct ieee80211com {
  struct ifnet *ic_ifp;
  int ic_if_flags;
  uint8_t ic_macaddr[6];
  void *ic_softc;
  int ic_opmode;
  int ic_state;
  int ic_flags;
  int ic_caps;
  int ic_curmode;
  int ic_fixed_rate;
  int ic_fixed_mcs;
  int ic_vhtcaps;
  struct ieee80211_channel *ic_ibss_chan;
  struct ieee80211_channel ic_channels[256];
  struct ieee80211_rateset ic_sup_rates[4];
  struct ieee80211_node *ic_bss;
  struct { unsigned int is_ccmp_dec_errs; } ic_stats;
  int (*ic_newstate)(struct ieee80211com *, enum ieee80211_state, int);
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
