#pragma once
#include "../iwm_atto_compat.h"
struct mbuf { void *m_data; unsigned int m_len; unsigned int m_pkthdr_len; struct mbuf *m_next; };
struct mbuf_list { struct mbuf *ml_head; struct mbuf *ml_tail; unsigned int ml_len; };
#define M_DONTWAIT 0
#define mtod(m,t) ((t)((m)->m_data))
#define MCLBYTES 2048
static inline void m_freem(struct mbuf *m){ (void)m; }
static inline struct mbuf *m_gethdr(int how, int type){ (void)how; (void)type; return NULL; }
#define ml_init(ml) do{ (ml)->ml_head=(ml)->ml_tail=NULL; (ml)->ml_len=0; }while(0)
#define ml_enqueue(ml,m) do{ (void)(ml); (void)(m); }while(0)
#define ml_empty(ml) ((ml)->ml_len==0)
