/*
 * Minimal register definitions for Intel 8265 / 8000-family (stage A).
 *
 * Derived from OpenBSD sys/dev/pci/if_iwmreg.h (Intel/OpenBSD).
 * Original license: dual BSD/GPLv2; this subset is used under the BSD
 * license. See README.atto for provenance.
 *
 * Copyright(c) 2005 - 2014 Intel Corporation. All rights reserved.
 * Copyright(c) 2013 - 2015 Intel Mobile Communications GmbH
 * Copyright(c) 2016 Intel Deutschland GmbH
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 *  * Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 *  * Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in
 *    the documentation and/or other materials provided with the
 *    distribution.
 *  * Neither the name Intel Corporation nor the names of its
 *    contributors may be used to endorse or promote products derived
 *    from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef ATTO_IWL8265_HW_H
#define ATTO_IWL8265_HW_H

#include <stdint.h>

#define IWM_CSR_HW_IF_CONFIG_REG 0x000
#define IWM_CSR_INT 0x008
#define IWM_CSR_INT_MASK 0x00c
#define IWM_CSR_FH_INT_STATUS 0x010
#define IWM_CSR_GPIO_IN 0x018
#define IWM_CSR_RESET 0x020
#define IWM_CSR_GP_CNTRL 0x024
#define IWM_CSR_HW_REV 0x028
#define IWM_CSR_EEPROM_REG 0x02c
#define IWM_CSR_EEPROM_GP 0x030

#define IWM_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY (0x00000001)
#define IWM_CSR_GP_CNTRL_REG_FLAG_INIT_DONE (0x00000004)
#define IWM_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ (0x00000008)

#define IWM_CSR_INT_BIT_FH_RX (1U << 31)
#define IWM_CSR_INT_BIT_HW_ERR (1U << 29)
#define IWM_CSR_INT_BIT_FH_TX (1U << 27)
#define IWM_CSR_INT_BIT_SW_ERR (1U << 25)
#define IWM_CSR_INT_BIT_RF_KILL (1U << 7)
#define IWM_CSR_INT_BIT_WAKEUP (1U << 1)
#define IWM_CSR_INT_BIT_ALIVE (1U << 0)

/* TFD sizing (from iwmreg.h, 8000-family context). */
#define IWM_NUM_OF_TBS 20

struct iwm_tfd_tb {
  uint32_t lo;
  uint16_t hi_n_len;
} __attribute__((packed));

struct iwm_tfd {
  uint8_t reserved1[3];
  uint8_t num_tbs;
  struct iwm_tfd_tb tbs[IWM_NUM_OF_TBS];
  uint32_t pad;
} __attribute__((packed));

#endif
