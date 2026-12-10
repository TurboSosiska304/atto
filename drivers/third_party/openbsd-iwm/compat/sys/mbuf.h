#pragma once
#include "../iwm_atto_compat.h"
struct mbuf { void *m_data; unsigned int m_len; unsigned int m_pkthdr_len; };
#define M_DONTWAIT 0
