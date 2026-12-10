#pragma once
#include "../iwm_atto_compat.h"
struct ifq { int ifq_len; int ifq_maxlen; void *ifq_head; void *ifq_tail; };
struct ifnet { int if_flags; int if_xflags; void *if_softc; char if_xname[16]; struct ifq if_snd; int if_oerrors; int if_ierrors; int if_capabilities; int if_timer; void (*if_start)(struct ifnet *); int (*if_ioctl)(struct ifnet *, unsigned long, void *); void (*if_watchdog)(struct ifnet *); int if_baudrate; };
#define IFF_RUNNING 0x40
#define IFF_UP 0x1
#define IFF_OACTIVE 0x400
#define IFF_DEBUG 0x4
#define IFF_ALLMULTI 0x200
#define IFQ_ENQUEUE(a,b) do{}while(0)
#define IFQ_DEQUEUE(a,b) do{ (b)=NULL; }while(0)
#define IFQ_IS_EMPTY(a) (1)
#define IFNET_SLOWHZ 1
