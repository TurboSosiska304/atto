#pragma once
#include "../iwm_atto_compat.h"
#ifndef PCI_COMMAND_STATUS_REG
#define PCI_COMMAND_STATUS_REG 0x04
#endif
#ifndef PCI_COMMAND_INTERRUPT_DISABLE
#define PCI_COMMAND_INTERRUPT_DISABLE 0x0400
#endif
#ifndef PCI_PCIE_LCSR
#define PCI_PCIE_LCSR 0x10
#endif
#ifndef PCI_PCIE_LCSR_ASPM_L1
#define PCI_PCIE_LCSR_ASPM_L1 0x0004
#endif
#ifndef PCI_PCIE_DCSR2
#define PCI_PCIE_DCSR2 0x28
#endif
#ifndef PCI_PCIE_DCSR2_LTREN
#define PCI_PCIE_DCSR2_LTREN 0x0400
#endif
#ifndef PCI_MAPREG_START
#define PCI_MAPREG_START 0x10
#endif
#ifndef PCI_MAPREG_TYPE_MEM
#define PCI_MAPREG_TYPE_MEM 0x0
#endif
