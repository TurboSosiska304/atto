#pragma once
#include "../iwm_atto_compat.h"
struct ifnet { int if_flags; void *if_softc; };
#define IFF_RUNNING 0x40
#define IFF_UP 0x1
