/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/audio.h>
#include <atto/cpu.h>
#include <atto/dma.h>
#include <atto/pci.h>
#include <atto/printk.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HDA_VENDOR_INTEL 0x8086U
#define HDA_DEVICE_ICH6 0x2668U

#define HDA_REG_GCAP 0x00
#define HDA_REG_GCTL 0x08
#define HDA_REG_STATESTS 0x0E
#define HDA_REG_INTCTL 0x20
#define HDA_REG_IC 0x60
#define HDA_REG_IR 0x64
#define HDA_REG_ICS 0x68

#define HDA_GCTL_CRST 0x00000001U
#define HDA_ICS_ICB 0x00000001U
#define HDA_ICS_IRV 0x00000002U

#define HDA_SD_CTL 0x00
#define HDA_SD_CTL_RUN 0x02U
#define HDA_SD_CTL_SRST 0x01U
#define HDA_SD_CTL_IOCE 0x04U
#define HDA_SD_CTL_STREAM_SHIFT 20
#define HDA_SD_STS 0x03
#define HDA_SD_LPIB 0x04
#define HDA_SD_CBL 0x08
#define HDA_SD_LVI 0x0C
#define HDA_SD_FMT 0x12
#define HDA_SD_BDPL 0x18
#define HDA_SD_BDPU 0x1C

#define HDA_VERB_GET_PARAM 0xF00U
#define HDA_VERB_GET_CONN_LIST 0xF02U
#define HDA_VERB_SET_POWER 0x705U
#define HDA_VERB_SET_STREAM_CH 0x706U
#define HDA_VERB_SET_PIN_CTRL 0x707U
#define HDA_VERB_SET_EAPD 0x70CU
#define HDA_VERB_SET_AMP_GAIN 0x300U
#define HDA_VERB_SET_CONV_FORMAT 0x200U

#define HDA_PARAM_VENDOR 0x00U
#define HDA_PARAM_NODE_COUNT 0x04U
#define HDA_PARAM_FUNC_GROUP_TYPE 0x05U
#define HDA_PARAM_AUDIO_CAP 0x09U
#define HDA_PARAM_PCM 0x0AU
#define HDA_PARAM_PIN_CAP 0x0CU
#define HDA_PARAM_CONN_LIST_LEN 0x0EU

#define HDA_AFG_TYPE 0x01U
#define HDA_WIDGET_AUDIO_OUT 0x0U
#define HDA_WIDGET_PIN 0x4U

#define HDA_PIN_OUT_CAP 0x10U

#define HDA_TIMEOUT 1000000U
/* Codec detection and tone draining are wall-clock bounded: an absent codec
 * or a stalled stream must not hang boot for a million 100 us delays. */
#define HDA_CODEC_TRIES 500U
#define HDA_TONE_TRIES 5000U
#define HDA_TONE_HZ 48000U
#define HDA_TONE_MS 200U
#define HDA_TONE_FRAMES ((HDA_TONE_HZ * HDA_TONE_MS) / 1000U)
#define HDA_TONE_BYTES (HDA_TONE_FRAMES * 4U)

struct hda_bdl_entry {
  uint64_t addr;
  uint32_t length;
  uint32_t flags;
} __attribute__((packed));

struct hda_state {
  volatile uint8_t *regs;
  uint8_t codec;
  uint8_t afg;
  uint8_t dac;
  uint8_t pin;
  uint8_t stream_index;
  volatile uint8_t *stream;
  struct hda_bdl_entry *bdl;
  uint64_t bdl_phys;
  uint8_t *pcm;
  uint64_t pcm_phys;
  bool ready;
};

static struct hda_state hda;

static inline uint32_t hda_read32(uint32_t reg) {
  return *(volatile uint32_t *)(hda.regs + reg);
}

static inline void hda_write32(uint32_t reg, uint32_t value) {
  *(volatile uint32_t *)(hda.regs + reg) = value;
}

static inline uint16_t hda_read16(uint32_t reg) {
  return *(volatile uint16_t *)(hda.regs + reg);
}

static inline void hda_write16(uint32_t reg, uint16_t value) {
  *(volatile uint16_t *)(hda.regs + reg) = value;
}

static inline uint8_t hda_read8(uint32_t reg) {
  return *(volatile uint8_t *)(hda.regs + reg);
}

static inline void hda_write8(uint32_t reg, uint8_t value) {
  *(volatile uint8_t *)(hda.regs + reg) = value;
}

static void hda_delay_us(uint32_t us) {
  volatile uint32_t i;
  uint32_t loops = us * 100U;

  for (i = 0; i < loops; i++)
    cpu_relax();
}

static bool hda_wait_clear(uint32_t reg, uint32_t mask, uint32_t timeout) {
  while (timeout-- != 0U) {
    if ((hda_read32(reg) & mask) == 0U)
      return true;
    cpu_relax();
  }
  return false;
}

static bool hda_wait_set(uint32_t reg, uint32_t mask, uint32_t timeout) {
  while (timeout-- != 0U) {
    if ((hda_read32(reg) & mask) != 0U)
      return true;
    cpu_relax();
  }
  return false;
}

static bool hda_cmd(uint8_t codec, uint8_t node, uint16_t verb,
                    uint16_t payload, uint32_t *response) {
  uint32_t value;
  uint32_t timeout = HDA_TIMEOUT;

  if (!hda_wait_clear(HDA_REG_ICS, HDA_ICS_ICB, timeout))
    return false;

  value = ((uint32_t)codec << 28) | ((uint32_t)node << 20) |
          ((uint32_t)verb << 8) | payload;
  hda_write32(HDA_REG_IR, 0);
  hda_write32(HDA_REG_IC, value);
  hda_write16(HDA_REG_ICS, (uint16_t)(HDA_ICS_IRV | HDA_ICS_ICB));

  while (timeout-- != 0U) {
    uint16_t ics = hda_read16(HDA_REG_ICS);

    if ((ics & (HDA_ICS_ICB | HDA_ICS_IRV)) == HDA_ICS_IRV) {
      if (response != NULL)
        *response = hda_read32(HDA_REG_IR);
      hda_write16(HDA_REG_ICS, HDA_ICS_IRV);
      return true;
    }
    cpu_relax();
  }

  return false;
}

static bool hda_get_param(uint8_t node, uint8_t param, uint32_t *value) {
  return hda_cmd(hda.codec, node, HDA_VERB_GET_PARAM, param, value);
}

static bool hda_set_power(uint8_t node) {
  return hda_cmd(hda.codec, node, HDA_VERB_SET_POWER, 0x00U, NULL);
}

static bool hda_reset_controller(void) {
  uint32_t gctl = hda_read32(HDA_REG_GCTL);

  hda_write32(HDA_REG_GCTL, gctl & ~HDA_GCTL_CRST);
  if (!hda_wait_clear(HDA_REG_GCTL, HDA_GCTL_CRST, HDA_TIMEOUT))
    return false;

  hda_delay_us(1000);

  gctl = hda_read32(HDA_REG_GCTL);
  hda_write32(HDA_REG_GCTL, gctl | HDA_GCTL_CRST);
  if (!hda_wait_set(HDA_REG_GCTL, HDA_GCTL_CRST, HDA_TIMEOUT))
    return false;

  hda_delay_us(1000);
  return true;
}

static bool hda_find_codec(void) {
  uint16_t stat;
  uint32_t timeout = HDA_CODEC_TRIES;

  while (timeout-- != 0U) {
    stat = hda_read16(HDA_REG_STATESTS);
    if (stat != 0U) {
      uint8_t i;

      for (i = 0; i < 15; i++) {
        if ((stat & (uint16_t)(1U << i)) != 0U) {
          hda.codec = i;
          return true;
        }
      }
    }
    hda_delay_us(1000);
  }

  return false;
}

static bool hda_find_afg(void) {
  uint32_t param = 0;
  uint8_t start;
  uint8_t count;
  uint8_t node;

  if (!hda_get_param(0, HDA_PARAM_NODE_COUNT, &param))
    return false;
  start = (uint8_t)((param >> 16) & 0xffU);
  count = (uint8_t)(param & 0xffU);

  for (node = start; node < (uint8_t)(start + count); node++) {
    uint32_t type = 0;

    if (!hda_get_param(node, HDA_PARAM_FUNC_GROUP_TYPE, &type))
      continue;
    type &= 0xffU;
    if (type == HDA_AFG_TYPE) {
      hda.afg = node;
      return true;
    }
  }

  return false;
}

static bool hda_widget_type(uint8_t node, uint8_t *type) {
  uint32_t cap = 0;

  if (!hda_get_param(node, HDA_PARAM_AUDIO_CAP, &cap))
    return false;
  *type = (uint8_t)((cap >> 20) & 0x0fU);
  return true;
}

static bool hda_pin_is_output(uint8_t node) {
  uint32_t cap = 0;

  if (!hda_get_param(node, HDA_PARAM_PIN_CAP, &cap))
    return false;
  return (cap & HDA_PIN_OUT_CAP) != 0U;
}

static bool hda_find_output_path(void) {
  uint32_t param = 0;
  uint8_t start;
  uint8_t count;
  uint8_t node;
  uint8_t dac = 0;
  uint8_t pin = 0;
  bool have_dac = false;
  bool have_pin = false;

  if (!hda_get_param(hda.afg, HDA_PARAM_NODE_COUNT, &param))
    return false;
  start = (uint8_t)((param >> 16) & 0xffU);
  count = (uint8_t)(param & 0xffU);

  for (node = start; node < (uint8_t)(start + count) && node != 0; node++) {
    uint8_t type = 0xffU;

    if (!hda_widget_type(node, &type))
      continue;
    if (!have_dac && type == HDA_WIDGET_AUDIO_OUT) {
      dac = node;
      have_dac = true;
    }
    if (!have_pin && type == HDA_WIDGET_PIN && hda_pin_is_output(node)) {
      pin = node;
      have_pin = true;
    }
  }

  if (!have_dac || !have_pin)
    return false;

  hda.dac = dac;
  hda.pin = pin;
  return true;
}

static bool hda_configure_codec(void) {
  uint32_t vendor = 0;

  if (!hda_get_param(0, HDA_PARAM_VENDOR, &vendor))
    vendor = 0;

  if (!hda_find_afg())
    return false;
  (void)hda_set_power(hda.afg);
  if (!hda_find_output_path())
    return false;
  (void)hda_set_power(hda.dac);
  (void)hda_set_power(hda.pin);

  /* Enable pin output and headphone amp if present. */
  (void)hda_cmd(hda.codec, hda.pin, HDA_VERB_SET_PIN_CTRL, 0xC0U, NULL);
  (void)hda_cmd(hda.codec, hda.pin, HDA_VERB_SET_EAPD, 0x02U, NULL);

  /* Unmute/set output amp gain on DAC and pin (left/right). */
  (void)hda_cmd(hda.codec, hda.dac, HDA_VERB_SET_AMP_GAIN, 0xB000U, NULL);
  (void)hda_cmd(hda.codec, hda.pin, HDA_VERB_SET_AMP_GAIN, 0xB000U, NULL);

  /* 48 kHz, 16-bit, 2 channels. */
  if (!hda_cmd(hda.codec, hda.dac, HDA_VERB_SET_CONV_FORMAT, 0x0011U, NULL))
    return false;
  /* Stream 1, channel 0. */
  if (!hda_cmd(hda.codec, hda.dac, HDA_VERB_SET_STREAM_CH, 0x10U, NULL))
    return false;

  printk("atto: hda codec vendor=0x%x afg=%u dac=%u pin=%u\n",
         (unsigned int)vendor, (unsigned int)hda.afg, (unsigned int)hda.dac,
         (unsigned int)hda.pin);
  return true;
}

static bool hda_setup_stream(void) {
  uint16_t gcap;
  uint8_t iss;
  uint8_t oss;
  uint32_t ctl;
  uint32_t timeout = HDA_TIMEOUT;

  gcap = hda_read16(HDA_REG_GCAP);
  iss = (uint8_t)((gcap >> 8) & 0x0fU);
  oss = (uint8_t)((gcap >> 12) & 0x0fU);
  if (oss == 0U)
    return false;

  hda.stream_index = 0;
  hda.stream = hda.regs + 0x80 + ((size_t)(iss + hda.stream_index) * 0x20U);

  /* Stop and reset the stream. */
  ctl = *(volatile uint32_t *)(hda.stream + HDA_SD_CTL);
  ctl &= ~(HDA_SD_CTL_RUN | HDA_SD_CTL_IOCE);
  *(volatile uint32_t *)(hda.stream + HDA_SD_CTL) = ctl;

  ctl = *(volatile uint32_t *)(hda.stream + HDA_SD_CTL);
  *(volatile uint32_t *)(hda.stream + HDA_SD_CTL) = ctl | HDA_SD_CTL_SRST;
  while (timeout-- != 0U) {
    if ((*(volatile uint32_t *)(hda.stream + HDA_SD_CTL) & HDA_SD_CTL_SRST) !=
        0U)
      break;
    cpu_relax();
  }
  if (timeout == 0U)
    return false;

  *(volatile uint32_t *)(hda.stream + HDA_SD_CTL) =
      *(volatile uint32_t *)(hda.stream + HDA_SD_CTL) & ~HDA_SD_CTL_SRST;
  timeout = HDA_TIMEOUT;
  while (timeout-- != 0U) {
    if ((*(volatile uint32_t *)(hda.stream + HDA_SD_CTL) & HDA_SD_CTL_SRST) ==
        0U)
      break;
    cpu_relax();
  }
  if (timeout == 0U)
    return false;

  hda.bdl = dma_alloc(sizeof(struct hda_bdl_entry) * 2U, &hda.bdl_phys);
  hda.pcm = dma_alloc(HDA_TONE_BYTES, &hda.pcm_phys);
  if (hda.bdl == NULL || hda.pcm == NULL)
    return false;

  memset(hda.bdl, 0, sizeof(struct hda_bdl_entry) * 2U);
  hda.bdl[0].addr = hda.pcm_phys;
  hda.bdl[0].length = HDA_TONE_BYTES;
  hda.bdl[0].flags = 1U; /* IOC */

  *(volatile uint32_t *)(hda.stream + HDA_SD_BDPL) = (uint32_t)hda.bdl_phys;
  *(volatile uint32_t *)(hda.stream + HDA_SD_BDPU) =
      (uint32_t)(hda.bdl_phys >> 32);
  *(volatile uint32_t *)(hda.stream + HDA_SD_CBL) = HDA_TONE_BYTES;
  *(volatile uint16_t *)(hda.stream + HDA_SD_LVI) = 0;
  *(volatile uint16_t *)(hda.stream + HDA_SD_FMT) = 0x0011U;

  /* Program stream number (1) in SDCTL bits 23:20. */
  ctl = *(volatile uint32_t *)(hda.stream + HDA_SD_CTL);
  ctl &= ~(0xFU << HDA_SD_CTL_STREAM_SHIFT);
  ctl |= (1U << HDA_SD_CTL_STREAM_SHIFT);
  *(volatile uint32_t *)(hda.stream + HDA_SD_CTL) = ctl;

  return true;
}

static void hda_fill_tone(void) {
  uint32_t i;

  /* 440 Hz square wave, 16-bit stereo little endian samples. */
  for (i = 0; i < HDA_TONE_FRAMES; i++) {
    uint32_t period = HDA_TONE_HZ / 440U;
    int16_t sample = ((i % period) < (period / 2U)) ? 12000 : -12000;
    size_t off = (size_t)i * 4U;

    hda.pcm[off + 0] = (uint8_t)((uint16_t)sample & 0xffU);
    hda.pcm[off + 1] = (uint8_t)(((uint16_t)sample >> 8) & 0xffU);
    hda.pcm[off + 2] = (uint8_t)((uint16_t)sample & 0xffU);
    hda.pcm[off + 3] = (uint8_t)(((uint16_t)sample >> 8) & 0xffU);
  }
}

bool hda_play_test_tone(void) {
  uint32_t ctl;
  uint32_t timeout = HDA_TONE_TRIES;
  uint32_t start_lpib;

  if (!hda.ready || hda.stream == NULL || hda.pcm == NULL)
    return false;

  hda_fill_tone();
  cpu_memory_barrier();

  /* Clear status bits. */
  hda_write8((uint32_t)(hda.stream - hda.regs) + HDA_SD_STS, 0x1CU);

  ctl = *(volatile uint32_t *)(hda.stream + HDA_SD_CTL);
  ctl |= HDA_SD_CTL_RUN | HDA_SD_CTL_IOCE;
  *(volatile uint32_t *)(hda.stream + HDA_SD_CTL) = ctl;

  start_lpib = *(volatile uint32_t *)(hda.stream + HDA_SD_LPIB);
  while (timeout-- != 0U) {
    uint32_t lpib = *(volatile uint32_t *)(hda.stream + HDA_SD_LPIB);
    uint8_t sts = hda_read8((uint32_t)(hda.stream - hda.regs) + HDA_SD_STS);

    if (lpib >= HDA_TONE_BYTES || lpib < start_lpib || (sts & 0x04U) != 0U)
      break;
    hda_delay_us(100);
  }

  ctl = *(volatile uint32_t *)(hda.stream + HDA_SD_CTL);
  ctl &= ~HDA_SD_CTL_RUN;
  *(volatile uint32_t *)(hda.stream + HDA_SD_CTL) = ctl;

  printk("atto: hda tone done\n");
  return true;
}

bool hda_init(void) {
  const struct pci_device *pci = NULL;
  uint32_t count;
  uint32_t i;
  size_t bar_size = 0;

  memset(&hda, 0, sizeof(hda));

  count = pci_device_count();
  for (i = 0; i < count; i++) {
    const struct pci_device *dev = pci_get_device(i);

    if (dev == NULL)
      continue;
    if (dev->vendor_id == HDA_VENDOR_INTEL &&
        dev->device_id == HDA_DEVICE_ICH6) {
      pci = dev;
      break;
    }
  }

  if (pci == NULL)
    return false;

  hda.regs = pci_map_bar(pci, 0, &bar_size);
  if (hda.regs == NULL) {
    printk("atto: hda BAR0 unavailable\n");
    return false;
  }

  if (!pci_enable_memory(pci) || !pci_enable_bus_master(pci)) {
    printk("atto: hda pci enable failed\n");
    return false;
  }

  hda_write32(HDA_REG_INTCTL, 0);
  if (!hda_reset_controller()) {
    printk("atto: hda reset failed\n");
    return false;
  }

  if (!hda_find_codec()) {
    printk("atto: hda no codec\n");
    return false;
  }

  if (!hda_configure_codec()) {
    printk("atto: hda codec config failed\n");
    return false;
  }

  if (!hda_setup_stream()) {
    printk("atto: hda stream setup failed\n");
    return false;
  }

  hda.ready = true;
  return true;
}
