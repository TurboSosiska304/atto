#pragma once
#include "../iwm_atto_compat.h"
struct ifnet { int if_flags; void *if_softc; int if_xname[1]; };
#define IFF_RUNNING 0x40
#define IFF_UP 0x1
#define IFF_OACTIVE 0x400
#define IFQ_ENQUEUE(a,b) do{}while(0)
#define IFQ_DEQUEUE(a,b) do{ (b)=NULL; }while(0)
#define IFQ_IS_EMPTY(a) (1)
#define IFNET_SLOWHZ 1
