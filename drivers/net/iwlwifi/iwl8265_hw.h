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
#define IWM_CSR_RESET_REG_FLAG_SW_RESET 0x00000080U
#define IWM_CSR_GP_CNTRL 0x024
#define IWM_CSR_HW_REV 0x028
#define IWM_CSR_HW_REV_DASH(_val) (((_val) & 0x0000003) >> 0)
#define IWM_CSR_HW_REV_STEP(_val) (((_val) & 0x000000C) >> 2)
#define IWM_CSR_EEPROM_REG 0x02c
#define IWM_CSR_EEPROM_GP 0x030

#define IWM_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY (0x00000001)
#define IWM_CSR_GP_CNTRL_REG_FLAG_INIT_DONE (0x00000004)
#define IWM_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ (0x00000008)

/*
 * CSR_INT bits (OpenBSD if_iwmreg.h v1.70, 8000 family).
 */
#define IWM_CSR_INT_BIT_FH_RX (1U << 31)
#define IWM_CSR_INT_BIT_HW_ERR (1U << 29)
#define IWM_CSR_INT_BIT_RX_PERIODIC (1U << 28)
#define IWM_CSR_INT_BIT_FH_TX (1U << 27)
#define IWM_CSR_INT_BIT_SW_ERR (1U << 25)
#define IWM_CSR_INT_BIT_RF_KILL (1U << 7)
#define IWM_CSR_INT_BIT_SW_RX (1U << 3)
#define IWM_CSR_INT_BIT_WAKEUP (1U << 1)
#define IWM_CSR_INT_BIT_ALIVE (1U << 0)

#define IWM_CSR_INI_SET_MASK                                                   \
  (IWM_CSR_INT_BIT_FH_RX | IWM_CSR_INT_BIT_HW_ERR |                            \
   IWM_CSR_INT_BIT_RX_PERIODIC | IWM_CSR_INT_BIT_FH_TX |                       \
   IWM_CSR_INT_BIT_SW_ERR | IWM_CSR_INT_BIT_RF_KILL | IWM_CSR_INT_BIT_SW_RX |  \
   IWM_CSR_INT_BIT_WAKEUP | IWM_CSR_INT_BIT_ALIVE)

#define IWM_CSR_INT_COALESCING 0x004
#define IWM_HOST_INT_TIMEOUT_DEF 0x40

#define IWM_CSR_DBG_HPET_MEM_REG 0x240
#define IWM_CSR_DBG_HPET_MEM_REG_VAL 0xffff0000

#define IWM_CSR_GIO_REG 0x03c
#define IWM_CSR_GIO_REG_VAL_L0S_ENABLED 0x00000002
#define IWM_CSR_GIO_CHICKEN_BITS 0x100
#define IWM_CSR_GIO_CHICKEN_BITS_REG_BIT_L1A_NO_L0S_RX (0x00800000)
#define IWM_CSR_GIO_CHICKEN_BITS_REG_BIT_DIS_L0S_EXIT_TIMER (0x20000000)
#define IWM_CSR_HW_IF_CONFIG_REG_BIT_HAP_WAKE_L1A (0x00080000)
#define IWM_CSR_HW_IF_CONFIG_REG_MSK_MAC_DASH (0x00000003)
#define IWM_CSR_HW_IF_CONFIG_REG_MSK_MAC_STEP (0x0000000C)
#define IWM_CSR_HW_IF_CONFIG_REG_BIT_MAC_SI (0x00000100)
#define IWM_CSR_HW_IF_CONFIG_REG_BIT_RADIO_SI (0x00000200)
#define IWM_CSR_HW_IF_CONFIG_REG_BIT_NIC_READY (0x00400000)
#define IWM_CSR_HW_IF_CONFIG_REG_MSK_PHY_TYPE (0x00000C00)
#define IWM_CSR_HW_IF_CONFIG_REG_MSK_PHY_DASH (0x00003000)
#define IWM_CSR_HW_IF_CONFIG_REG_MSK_PHY_STEP (0x0000C000)
#define IWM_CSR_HW_IF_CONFIG_REG_POS_MAC_DASH (0)
#define IWM_CSR_HW_IF_CONFIG_REG_POS_MAC_STEP (2)
#define IWM_CSR_HW_IF_CONFIG_REG_POS_PHY_TYPE (10)
#define IWM_CSR_HW_IF_CONFIG_REG_POS_PHY_DASH (12)
#define IWM_CSR_HW_IF_CONFIG_REG_POS_PHY_STEP (14)

#define IWM_FW_PHY_CFG_RADIO_TYPE_POS 0
#define IWM_FW_PHY_CFG_RADIO_TYPE (0x3 << IWM_FW_PHY_CFG_RADIO_TYPE_POS)
#define IWM_FW_PHY_CFG_RADIO_STEP_POS 2
#define IWM_FW_PHY_CFG_RADIO_STEP (0x3 << IWM_FW_PHY_CFG_RADIO_STEP_POS)
#define IWM_FW_PHY_CFG_RADIO_DASH_POS 4
#define IWM_FW_PHY_CFG_RADIO_DASH (0x3 << IWM_FW_PHY_CFG_RADIO_DASH_POS)

/* DRAM interrupt table (documented; do not confuse with MAC shadow). */
#define IWM_CSR_DRAM_INT_TBL_REG 0x0A0
#define IWM_CSR_MAC_SHADOW_REG_CTRL 0x0A8 /* 6000 and up */

#define IWM_CSR_GP_CNTRL_REG_VAL_MAC_ACCESS_EN (0x00000001)
#define IWM_CSR_GP_CNTRL_REG_FLAG_GOING_TO_SLEEP (0x00000010)
#define IWM_CSR_GP_CNTRL_REG_FLAG_HW_RF_KILL_SW (0x08000000)

#define IWM_CSR_UCODE_DRV_GP1 0x054
#define IWM_CSR_UCODE_DRV_GP1_SET 0x058
#define IWM_CSR_UCODE_DRV_GP1_CLR 0x05c
#define IWM_CSR_UCODE_DRV_GP2 0x060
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
#define IWM_APMG_RTC_INT_STT_REG (IWM_APMG_BASE + 0x001c)
#define IWM_APMG_RTC_INT_STT_RFKILL (0x10000000)

#define IWM_LMPM_SECURE_UCODE_LOAD_CPU1_HDR_ADDR 0x1e78
#define IWM_LMPM_SECURE_UCODE_LOAD_CPU2_HDR_ADDR 0x1e7c

#define IWM_RELEASE_CPU_RESET 0x300c
#define IWM_RELEASE_CPU_RESET_BIT 0x1000000
/* WFPM GP2 - Linux 8000 loader writes 0x01010101 before CPU reset release
 * (documentation reference only; value/address from Linux iwl-prph.h). */
#define IWM_WFPM_GP2 0xA030B4

#define IWM_LMPM_CHICK 0xA02C00
#define IWM_LMPM_CHICK_EXTENDED_ADDR_SPACE 0x01

#define IWM_FH_UCODE_LOAD_STATUS 0x1af0

/* 8000 firmware section separators (OpenBSD if_iwmreg.h). */
#define IWM_CPU1_CPU2_SEPARATOR_SECTION 0xFFFFCCCCU
#define IWM_PAGING_SEPARATOR_SECTION 0xAAAABBBBU

/*
 * 8000-family secure boot / ucode status registers (OpenBSD if_iwmreg.h).
 * Used as read-only diagnostics after section load.
 */
/*
 * FreeBSD/OpenBSD iwmreg.h: secure-boot CPU status registers (8265/8000).
 * CSR_SECURE_BOOT_CPU*_STATUS_ADDR at 0x100 are legacy/suspicious in our
 * vendored header copy; SB_CPU_*_STATUS are the primary diagnostic registers.
 */
#define IWM_SB_CPU_1_STATUS 0xA01E30U
#define IWM_SB_CPU_2_STATUS 0xA01E34U
#define IWM_CSR_SECURE_BOOT_CPU1_STATUS_ADDR 0x100
#define IWM_CSR_SECURE_BOOT_CPU2_STATUS_ADDR 0x100
#define IWM_CSR_SECURE_BOOT_CPU_STATUS_VERF_STATUS 0x00000003U
#define IWM_CSR_SECURE_BOOT_CPU_STATUS_VERF_COMPLETED 0x00000002U
#define IWM_CSR_SECURE_BOOT_CPU_STATUS_VERF_SUCCESS 0x00000004U
#define IWM_CSR_SECURE_BOOT_CPU_STATUS_VERF_FAIL 0x00000008U
#define IWM_CSR_SECURE_BOOT_CPU_STATUS_SIGN_VERF_FAIL 0x00000010U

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

#define IWM_FH_MEM_RCSR_LOWER_BOUND (IWM_FH_MEM_LOWER_BOUND + 0xC00)
#define IWM_FH_MEM_RCSR_CHNL0 (IWM_FH_MEM_RCSR_LOWER_BOUND)
#define IWM_FH_MEM_RCSR_CHNL0_CONFIG_REG (IWM_FH_MEM_RCSR_CHNL0)
#define IWM_FH_MEM_RCSR_CHNL0_RBDCB_WPTR (IWM_FH_MEM_RCSR_CHNL0 + 0x8)
#define IWM_FH_MEM_RCSR_CHNL0_FLUSH_RB_REQ (IWM_FH_MEM_RCSR_CHNL0 + 0x10)

#define IWM_FH_RCSR_RX_CONFIG_REG_IRQ_RBTH_POS 4
#define IWM_RX_RB_TIMEOUT 0x11
#define IWM_FH_RCSR_RX_CONFIG_CHNL_EN_ENABLE_VAL 0x80000000
#define IWM_FH_RCSR_RX_CONFIG_REG_VAL_RB_SIZE_4K 0x00000000
#define IWM_FH_RCSR_CHNL0_RX_IGNORE_RXF_EMPTY 0x00000004
#define IWM_FH_RCSR_CHNL0_RX_CONFIG_IRQ_DEST_INT_HOST_VAL 0x00001000
#define IWM_FH_RCSR_RX_CONFIG_RBDCB_SIZE_POS 20

#define IWM_FH_MEM_RSCSR_LOWER_BOUND (IWM_FH_MEM_LOWER_BOUND + 0xBC0)
#define IWM_FH_MEM_RSCSR_CHNL0 (IWM_FH_MEM_RSCSR_LOWER_BOUND)
#define IWM_FH_RSCSR_CHNL0_STTS_WPTR_REG (IWM_FH_MEM_RSCSR_CHNL0)
#define IWM_FH_RSCSR_CHNL0_RBDCB_BASE_REG (IWM_FH_MEM_RSCSR_CHNL0 + 0x004)
#define IWM_FH_RSCSR_CHNL0_RBDCB_WPTR_REG (IWM_FH_MEM_RSCSR_CHNL0 + 0x008)
#define IWM_FH_RSCSR_CHNL0_WPTR IWM_FH_RSCSR_CHNL0_RBDCB_WPTR_REG
#define IWM_FW_RSCSR_CHNL0_RXDCB_RDPTR_REG (IWM_FH_MEM_RSCSR_CHNL0 + 0x00c)
#define IWM_FH_RSCSR_CHNL0_RDPTR IWM_FW_RSCSR_CHNL0_RXDCB_RDPTR_REG

/* Keep Warm page (OpenBSD if_iwmreg.h). */
#define IWM_FH_KW_MEM_ADDR_REG (IWM_FH_MEM_LOWER_BOUND + 0x97C)

/*
 * Tx DMA circular buffer base (CBBC) per queue (OpenBSD if_iwmreg.h).
 * Used by iwm_nic_tx_init() to program TX queue descriptor addresses.
 */
#define IWM_FH_MEM_CBBC_0_15_LOWER_BOUND (IWM_FH_MEM_LOWER_BOUND + 0x9D0)
#define IWM_FH_MEM_CBBC_16_19_LOWER_BOUND (IWM_FH_MEM_LOWER_BOUND + 0xBF0)
#define IWM_FH_MEM_CBBC_20_31_LOWER_BOUND (IWM_FH_MEM_LOWER_BOUND + 0xB20)

static inline uint32_t iwm_fh_mem_cbbc_queue(uint32_t chnl) {
  if (chnl < 16)
    return IWM_FH_MEM_CBBC_0_15_LOWER_BOUND + 4 * chnl;
  if (chnl < 20)
    return IWM_FH_MEM_CBBC_16_19_LOWER_BOUND + 4 * (chnl - 16);
  return IWM_FH_MEM_CBBC_20_31_LOWER_BOUND + 4 * (chnl - 20);
}

/* Scheduler registers (OpenBSD if_iwmreg.h). */
#define IWM_SCD_BASE 0x00a02c00U
#define IWM_SCD_TXFACT (IWM_SCD_BASE + 0x10)
#define IWM_SCD_GP_CTRL (IWM_SCD_BASE + 0x1a8)
#define IWM_SCD_GP_CTRL_ENABLE_31_QUEUES (1U << 0)
#define IWM_SCD_GP_CTRL_AUTO_ACTIVE_MODE (1U << 18)

/* Command queue used for first-alive bring-up. */
#define IWM_CMD_QUEUE 9U
#define IWM_NUM_TX_QUEUES 32U

#define IWM_FH_MEM_RSSR_LOWER_BOUND (IWM_FH_MEM_LOWER_BOUND + 0xC40)
#define IWM_FH_MEM_RSSR_RX_STATUS_REG (IWM_FH_MEM_RSSR_LOWER_BOUND + 0x004)
#define IWM_FH_RSSR_CHNL0_RX_STATUS_CHNL_IDLE (0x01000000)

#define IWM_RX_QUEUE_SIZE 256
#define IWM_RX_QUEUE_SIZE_LOG 8
#define IWM_RB_SIZE_4K 4096

/*
 * FH INT status bits (OpenBSD if_iwmreg.h v1.70).
 * RX_CHNL0 is bit 16, TX_CHNL0 is bit 0.
 */
#define IWM_CSR_FH_INT_RX_CHNL0 (1U << 16)
#define IWM_CSR_FH_INT_TX_CHNL0 (1U << 0)
#define IWM_CSR_FH_INT_RX_MASK IWM_CSR_FH_INT_RX_CHNL0
#define IWM_CSR_FH_INT_TX_MASK IWM_CSR_FH_INT_TX_CHNL0
#define IWM_CSR_FH_INT_ERR_MASK 0x40000000U

#define IWM_ALIVE 0x1
#define IWM_ALIVE_STATUS_OK 0xCAFE

struct iwm_rb_status {
  uint16_t closed_rb_num;
  uint16_t closed_fr_num;
  uint16_t finished_rb_num;
  uint16_t finished_fr_nam;
  uint32_t unused;
} __attribute__((packed));

struct iwm_cmd_header {
  uint8_t cmd;
  uint8_t flags;
  uint16_t sequence;
} __attribute__((packed));

struct iwm_rx_packet {
  uint32_t len_n_flags;
  struct iwm_cmd_header hdr;
  uint8_t data[];
} __attribute__((packed));

#define IWM_FH_RSCSR_FRAME_SIZE_MSK 0x00003fff

struct iwm_alive_resp_v3 {
  uint16_t status;
  uint16_t flags;
  uint8_t ucode_minor;
  uint8_t ucode_major;
  uint16_t id;
  uint8_t api_minor;
  uint8_t api_major;
  uint8_t ver_subtype;
  uint8_t ver_type;
  uint8_t mac;
  uint8_t opt;
  uint16_t reserved2;
  uint32_t timestamp;
  uint32_t error_event_table_ptr;
  uint32_t log_event_table_ptr;
  uint32_t cpu_register_ptr;
  uint32_t dbgm_config_ptr;
  uint32_t alive_counter_ptr;
  uint32_t scd_base_ptr;
  uint32_t st_fwrd_addr;
  uint32_t st_fwrd_size;
  uint32_t umac_error_event_table_ptr;
  uint32_t umac_log_event_table_ptr;
  uint32_t umac_error_info_addr;
  uint32_t umac_recovery_timer;
} __attribute__((packed));
#endif

#define IWM_CSR_GIO_CHICKEN_BITS_REG_BIT_DIS_L0S_EXIT_TIMER (0x20000000)

#define IWM_APMG_RTC_INT_STT_REG (IWM_APMG_BASE + 0x001c)
#define IWM_APMG_RTC_INT_STT_RFKILL (0x10000000)

#define IWM_OSC_CLK (0xa04068)
#define IWM_OSC_CLK_FORCE_CONTROL (0x8)

/* PCIe capability register offsets/bits (OpenBSD pcireg.h equivalents). */
#define IWM_PCI_PCIE_LCSR 0x10
#define IWM_PCI_PCIE_LCSR_ASPM_L1 0x0004
#define IWM_PCI_PCIE_DCSR2 0x28
#define IWM_PCI_PCIE_DCSR2_LTREN 0x0400
