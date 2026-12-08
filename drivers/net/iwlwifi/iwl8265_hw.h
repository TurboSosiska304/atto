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

#define IWM_CSR_INI_SET_MASK                                                   \
  (IWM_CSR_INT_BIT_FH_RX | IWM_CSR_INT_BIT_HW_ERR | IWM_CSR_INT_BIT_FH_TX |    \
   IWM_CSR_INT_BIT_SW_ERR | IWM_CSR_INT_BIT_RF_KILL | IWM_CSR_INT_BIT_WAKEUP | \
   IWM_CSR_INT_BIT_ALIVE)

#define IWM_CSR_DBG_HPET_MEM_REG 0x240
#define IWM_CSR_DBG_HPET_MEM_REG_VAL 0xffff0000

#define IWM_CSR_GIO_REG 0x03c
#define IWM_CSR_GIO_REG_VAL_L0S_ENABLED 0x00000002
#define IWM_CSR_GIO_CHICKEN_BITS 0x100
#define IWM_CSR_GIO_CHICKEN_BITS_REG_BIT_L1A_NO_L0S_RX (0x00800000)
#define IWM_CSR_HW_IF_CONFIG_REG_BIT_HAP_WAKE_L1A (0x00080000)

#define IWM_CSR_GP_CNTRL_REG_VAL_MAC_ACCESS_EN (0x00000001)
#define IWM_CSR_GP_CNTRL_REG_FLAG_GOING_TO_SLEEP (0x00000010)

#define IWM_CSR_UCODE_DRV_GP1 0x054
#define IWM_CSR_UCODE_DRV_GP1_SET 0x058
#define IWM_CSR_UCODE_DRV_GP1_CLR 0x05c
#define IWM_CSR_UCODE_SW_BIT_RFKILL (1U << 1)
#define IWM_CSR_UCODE_DRV_GP1_BIT_CMD_BLOCKED (1U << 2)

#define IWM_CSR_MBOX_SET_REG 0x088
#define IWM_CSR_MBOX_SET_REG_OS_ALIVE 0x20

#define IWM_HBUS_BASE 0x400
#define IWM_HBUS_TARG_MEM_RADDR (IWM_HBUS_BASE + 0x00c)
#define IWM_HBUS_TARG_MEM_WADDR (IWM_HBUS_BASE + 0x010)
#define IWM_HBUS_TARG_MEM_WDAT (IWM_HBUS_BASE + 0x018)
#define IWM_HBUS_TARG_MEM_RDAT (IWM_HBUS_BASE + 0x01c)
#define IWM_HBUS_TARG_PRPH_WADDR (IWM_HBUS_BASE + 0x044)
#define IWM_HBUS_TARG_PRPH_RADDR (IWM_HBUS_BASE + 0x048)
#define IWM_HBUS_TARG_PRPH_WDAT (IWM_HBUS_BASE + 0x04c)
#define IWM_HBUS_TARG_PRPH_RDAT (IWM_HBUS_BASE + 0x050)

#define IWM_PRPH_BASE 0x00000
#define IWM_APMG_BASE (IWM_PRPH_BASE + 0x3000)
#define IWM_APMG_CLK_EN_REG (IWM_APMG_BASE + 0x0004)
#define IWM_APMG_CLK_DIS_REG (IWM_APMG_BASE + 0x0008)
#define IWM_APMG_PS_CTRL_REG (IWM_APMG_BASE + 0x000c)
#define IWM_APMG_PCIDEV_STT_REG (IWM_APMG_BASE + 0x0010)
#define IWM_APMG_CLK_VAL_DMA_CLK_RQT (0x00000200)
#define IWM_APMG_PCIDEV_STT_VAL_L1_ACT_DIS (0x00000800)

#define IWM_LMPM_SECURE_UCODE_LOAD_CPU1_HDR_ADDR 0x1e78
#define IWM_LMPM_SECURE_UCODE_LOAD_CPU2_HDR_ADDR 0x1e7c

#define IWM_RELEASE_CPU_RESET 0x300c
#define IWM_RELEASE_CPU_RESET_BIT 0x1000000

#define IWM_LMPM_CHICK 0xA02C00
#define IWM_LMPM_CHICK_EXTENDED_ADDR_SPACE 0x01

#define IWM_FH_UCODE_LOAD_STATUS 0x1af0

#define IWM_FH_MEM_LOWER_BOUND 0x1000
#define IWM_FH_MEM_TB_MAX_LENGTH 0x20000
#define IWM_FW_MEM_EXTENDED_START 0x40000
#define IWM_FW_MEM_EXTENDED_END 0x57FFF

#define IWM_FH_TFDIB_LOWER_BOUND (IWM_FH_MEM_LOWER_BOUND + 0x900)
#define IWM_FH_TFDIB_CTRL0_REG(_chnl) (IWM_FH_TFDIB_LOWER_BOUND + 0x8 * (_chnl))
#define IWM_FH_TFDIB_CTRL1_REG(_chnl)                                          \
  (IWM_FH_TFDIB_LOWER_BOUND + 0x8 * (_chnl) + 0x4)
#define IWM_FH_MEM_TFDIB_DRAM_ADDR_LSB_MSK (0xFFFFFFFF)
#define IWM_FH_MEM_TFDIB_REG1_ADDR_BITSHIFT 28

#define IWM_FH_TCSR_LOWER_BOUND (IWM_FH_MEM_LOWER_BOUND + 0xD00)
#define IWM_FH_TCSR_CHNL_TX_CONFIG_REG(_chnl)                                  \
  (IWM_FH_TCSR_LOWER_BOUND + 0x20 * (_chnl))
#define IWM_FH_TCSR_CHNL_TX_BUF_STS_REG(_chnl)                                 \
  (IWM_FH_TCSR_LOWER_BOUND + 0x20 * (_chnl) + 0x8)
#define IWM_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CREDIT_DISABLE (0x00000000)
#define IWM_FH_TCSR_TX_CONFIG_REG_VAL_CIRQ_HOST_ENDTFD (0x00100000)
#define IWM_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CHNL_PAUSE (0x00000000)
#define IWM_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CHNL_ENABLE (0x80000000)
#define IWM_FH_TCSR_CHNL_TX_BUF_STS_REG_VAL_TFDB_VALID (0x00000003)
#define IWM_FH_TCSR_CHNL_TX_BUF_STS_REG_POS_TB_NUM (20)
#define IWM_FH_TCSR_CHNL_TX_BUF_STS_REG_POS_TB_IDX (12)

#define IWM_FH_SRVC_CHNL 9
#define IWM_FH_SRVC_LOWER_BOUND (IWM_FH_MEM_LOWER_BOUND + 0x9C8)
#define IWM_FH_SRVC_CHNL_SRAM_ADDR_REG(_chnl)                                  \
  (IWM_FH_SRVC_LOWER_BOUND + ((_chnl) - 9) * 0x4)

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
