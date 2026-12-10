#pragma once
#include "../iwm_atto_compat.h"

struct ieee80211_frame { uint8_t i_fc[2]; uint8_t i_dur[2]; uint8_t i_addr1[6]; uint8_t i_addr2[6]; uint8_t i_addr3[6]; uint8_t i_seq[2]; } __packed;
struct ieee80211_radiotap_header { uint8_t it_version; uint8_t it_pad; uint16_t it_len; uint32_t it_present; } __packed;
struct ieee80211com { int ic_if_flags; uint8_t ic_macaddr[6]; void *ic_softc; };
struct ieee80211_node { uint8_t ni_macaddr[6]; int ni_state; };
struct ieee80211_channel { int ic_freq; int ic_flags; };
#define IEEE80211_S_RUN 5
#define IEEE80211_FC0_SUBTYPE_MASK 0xf0
#define IEEE80211_FC0_TYPE_DATA 0x08
#define IEEE80211_FC0_TYPE_MGT 0x00
#define IEEE80211_FC0_SUBTYPE_QOS 0x80
#define IEEE80211_QOS_TXOP 0x00ff
#define IEEE80211_FC1_DIR_TODS 0x01
#define IEEE80211_FC1_PROTECTED 0x40
#define IEEE80211_SCTL_SEQ 0xfff0
