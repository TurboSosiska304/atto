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
/* Codec detection and stream draining are wall-clock bounded: an absent codec
 * or a stalled stream must not hang boot for a million 100 us delays. */
#define HDA_CODEC_TRIES 500U
/* 100 us poll interval * 200000 = 20 s max playback wait. */
#define HDA_TONE_TRIES 200000U
#define HDA_SAMPLE_HZ 48000U
#define HDA_CHUNK_FRAMES 8192U
#define HDA_CHUNK_BYTES (HDA_CHUNK_FRAMES * 4U)
#define HDA_BDL_COUNT 2U
#define HDA_RING_BYTES (HDA_CHUNK_BYTES * HDA_BDL_COUNT)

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

struct hda_note {
  uint16_t hz;
  uint16_t ms;
};

static struct hda_state hda;

/*
 * Bach, Minuet in G major, BWV Anh. 114 (formerly attr. Bach; now commonly
 * attributed to Christian Petzold). Public domain. Opening 10 bars in 3/4 at
 * 120 BPM (quarter = 500 ms, eighth = 250 ms), ~15 seconds.
 */
static const struct hda_note hda_minuet[] = {
    /* Bar 1 */
    {587, 500}, /* D5 */
    {392, 250}, /* G4 */
    {440, 250}, /* A4 */
    {494, 250}, /* B4 */
    {523, 250}, /* C5 */
    /* Bar 2 */
    {587, 500}, /* D5 */
    {392, 500}, /* G4 */
    {392, 500}, /* G4 */
    /* Bar 3 */
    {659, 500}, /* E5 */
    {523, 250}, /* C5 */
    {587, 250}, /* D5 */
    {659, 250}, /* E5 */
    {740, 250}, /* F#5 */
    /* Bar 4 */
    {784, 500}, /* G5 */
    {392, 500}, /* G4 */
    {392, 500}, /* G4 */
    /* Bar 5 */
    {523, 500}, /* C5 */
    {587, 250}, /* D5 */
    {523, 250}, /* C5 */
    {494, 250}, /* B4 */
    {440, 250}, /* A4 */
    /* Bar 6 */
    {494, 500}, /* B4 */
    {523, 250}, /* C5 */
    {494, 250}, /* B4 */
    {440, 250}, /* A4 */
    {392, 250}, /* G4 */
    /* Bar 7 */
    {370, 500}, /* F#4 */
    {392, 250}, /* G4 */
    {440, 250}, /* A4 */
    {494, 250}, /* B4 */
    {392, 250}, /* G4 */
    /* Bar 8 */
    {494, 500},  /* B4 */
    {440, 1000}, /* A4 (half) */
    /* Bar 9 (repeat opening) */
    {587, 500}, /* D5 */
    {392, 250}, /* G4 */
    {440, 250}, /* A4 */
    {494, 250}, /* B4 */
    {523, 250}, /* C5 */
    /* Bar 10 */
    {587, 500}, /* D5 */
    {392, 500}, /* G4 */
    {392, 500}, /* G4 */
};

#define HDA_MINUET_NOTES (sizeof(hda_minuet) / sizeof(hda_minuet[0]))

/* One period sine table, amplitude 32767. */
static const int16_t hda_sin[256] = {
    0,      804,    1608,   2410,   3212,   4011,   4808,   5602,   6393,
    7179,   7962,   8739,   9512,   10278,  11039,  11793,  12539,  13279,
    14010,  14732,  15446,  16151,  16846,  17530,  18204,  18868,  19519,
    20159,  20787,  21403,  22005,  22594,  23170,  23731,  24279,  24811,
    25329,  25832,  26319,  26790,  27245,  27683,  28105,  28510,  28898,
    29268,  29621,  29956,  30273,  30571,  30852,  31113,  31356,  31580,
    31785,  31971,  32137,  32285,  32412,  32521,  32609,  32678,  32728,
    32757,  32767,  32757,  32728,  32678,  32609,  32521,  32412,  32285,
    32137,  31971,  31785,  31580,  31356,  31113,  30852,  30571,  30273,
    29956,  29621,  29268,  28898,  28510,  28105,  27683,  27245,  26790,
    26319,  25832,  25329,  24811,  24279,  23731,  23170,  22594,  22005,
    21403,  20787,  20159,  19519,  18868,  18204,  17530,  16846,  16151,
    15446,  14732,  14010,  13279,  12539,  11793,  11039,  10278,  9512,
    8739,   7962,   7179,   6393,   5602,   4808,   4011,   3212,   2410,
    1608,   804,    0,      -804,   -1608,  -2410,  -3212,  -4011,  -4808,
    -5602,  -6393,  -7179,  -7962,  -8739,  -9512,  -10278, -11039, -11793,
    -12539, -13279, -14010, -14732, -15446, -16151, -16846, -17530, -18204,
    -18868, -19519, -20159, -20787, -21403, -22005, -22594, -23170, -23731,
    -24279, -24811, -25329, -25832, -26319, -26790, -27245, -27683, -28105,
    -28510, -28898, -29268, -29621, -29956, -30273, -30571, -30852, -31113,
    -31356, -31580, -31785, -31971, -32137, -32285, -32412, -32521, -32609,
    -32678, -32728, -32757, -32767, -32757, -32728, -32678, -32609, -32521,
    -32412, -32285, -32137, -31971, -31785, -31580, -31356, -31113, -30852,
    -30571, -30273, -29956, -29621, -29268, -28898, -28510, -28105, -27683,
    -27245, -26790, -26319, -25832, -25329, -24811, -24279, -23731, -23170,
    -22594, -22005, -21403, -20787, -20159, -19519, -18868, -18204, -17530,
    -16846, -16151, -15446, -14732, -14010, -13279, -12539, -11793, -11039,
    -10278, -9512,  -8739,  -7962,  -7179,  -6393,  -5602,  -4808,  -4011,
    -3212,  -2410,  -1608,  -804,
};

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

  hda.bdl =
      dma_alloc(sizeof(struct hda_bdl_entry) * HDA_BDL_COUNT, &hda.bdl_phys);
  hda.pcm = dma_alloc(HDA_RING_BYTES, &hda.pcm_phys);
  if (hda.bdl == NULL || hda.pcm == NULL)
    return false;

  memset(hda.bdl, 0, sizeof(struct hda_bdl_entry) * HDA_BDL_COUNT);
  hda.bdl[0].addr = hda.pcm_phys;
  hda.bdl[0].length = HDA_CHUNK_BYTES;
  hda.bdl[0].flags = 0U;
  hda.bdl[1].addr = hda.pcm_phys + HDA_CHUNK_BYTES;
  hda.bdl[1].length = HDA_CHUNK_BYTES;
  hda.bdl[1].flags = 0U;

  *(volatile uint32_t *)(hda.stream + HDA_SD_BDPL) = (uint32_t)hda.bdl_phys;
  *(volatile uint32_t *)(hda.stream + HDA_SD_BDPU) =
      (uint32_t)(hda.bdl_phys >> 32);
  *(volatile uint32_t *)(hda.stream + HDA_SD_CBL) = HDA_RING_BYTES;
  *(volatile uint16_t *)(hda.stream + HDA_SD_LVI) =
      (uint16_t)(HDA_BDL_COUNT - 1U);
  *(volatile uint16_t *)(hda.stream + HDA_SD_FMT) = 0x0011U;

  /* Program stream number (1) in SDCTL bits 23:20. */
  ctl = *(volatile uint32_t *)(hda.stream + HDA_SD_CTL);
  ctl &= ~(0xFU << HDA_SD_CTL_STREAM_SHIFT);
  ctl |= (1U << HDA_SD_CTL_STREAM_SHIFT);
  *(volatile uint32_t *)(hda.stream + HDA_SD_CTL) = ctl;

  return true;
}

static uint32_t hda_note_frames(const struct hda_note *note) {
  return (uint32_t)note->ms * (HDA_SAMPLE_HZ / 1000U);
}

static uint32_t hda_minuet_total_frames(void) {
  size_t i;
  uint32_t total = 0;

  for (i = 0; i < HDA_MINUET_NOTES; i++)
    total += hda_note_frames(&hda_minuet[i]);
  return total;
}

static uint32_t hda_minuet_total_ms(void) {
  size_t i;
  uint32_t total = 0;

  for (i = 0; i < HDA_MINUET_NOTES; i++)
    total += hda_minuet[i].ms;
  return total;
}

static void hda_sample_note(const struct hda_note *note, uint32_t frame,
                            uint32_t total_frames, uint32_t *phase,
                            int16_t *left, int16_t *right) {
  uint32_t env = 32767U;
  uint32_t attack = HDA_SAMPLE_HZ / 200U; /* 5 ms */
  uint32_t release = HDA_SAMPLE_HZ / 200U;
  uint32_t step;
  int32_t sample;

  if (note->hz == 0U || total_frames == 0U) {
    *left = 0;
    *right = 0;
    return;
  }

  if (attack > total_frames / 2U)
    attack = total_frames / 2U;
  if (release > total_frames - attack)
    release = total_frames - attack;

  if (frame < attack && attack > 0U)
    env = (uint32_t)((uint64_t)frame * 32767U / attack);
  else if (release > 0U && frame + release > total_frames)
    env = (uint32_t)((uint64_t)(total_frames - frame) * 32767U / release);

  step = (uint32_t)(((uint64_t)note->hz << 32) / HDA_SAMPLE_HZ);
  *phase += step;
  sample = (int32_t)hda_sin[(*phase >> 24) & 0xffU];
  sample = (sample * 14000) / 32767;
  sample = (sample * (int32_t)env) / 32767;
  if (sample > 32767)
    sample = 32767;
  if (sample < -32768)
    sample = -32768;
  *left = (int16_t)sample;
  *right = (int16_t)sample;
}

struct hda_seq {
  size_t note_index;
  uint32_t note_frame;
  uint32_t phase;
  uint32_t frames_done;
  uint32_t total_frames;
};

static void hda_seq_init(struct hda_seq *seq, uint32_t total_frames) {
  seq->note_index = 0;
  seq->note_frame = 0;
  seq->phase = 0;
  seq->frames_done = 0;
  seq->total_frames = total_frames;
}

static void hda_render_chunk(struct hda_seq *seq, uint8_t *dst,
                             uint32_t frames) {
  uint32_t i;

  for (i = 0; i < frames; i++) {
    int16_t left = 0;
    int16_t right = 0;

    if (seq->frames_done < seq->total_frames &&
        seq->note_index < HDA_MINUET_NOTES) {
      const struct hda_note *note = &hda_minuet[seq->note_index];
      uint32_t note_frames = hda_note_frames(note);

      hda_sample_note(note, seq->note_frame, note_frames, &seq->phase, &left,
                      &right);
      seq->note_frame++;
      seq->frames_done++;
      if (seq->note_frame >= note_frames) {
        seq->note_index++;
        seq->note_frame = 0;
        seq->phase = 0;
      }
    } else {
      seq->frames_done++;
    }

    dst[i * 4U + 0] = (uint8_t)((uint16_t)left & 0xffU);
    dst[i * 4U + 1] = (uint8_t)(((uint16_t)left >> 8) & 0xffU);
    dst[i * 4U + 2] = (uint8_t)((uint16_t)right & 0xffU);
    dst[i * 4U + 3] = (uint8_t)(((uint16_t)right >> 8) & 0xffU);
  }
}

static uint32_t hda_stream_lpib(void) {
  return *(volatile uint32_t *)(hda.stream + HDA_SD_LPIB);
}

bool hda_play_test_tone(void) {
  struct hda_seq seq;
  uint32_t ctl;
  uint32_t total_frames;
  uint32_t total_ms;
  uint32_t frames_generated = 0;
  uint32_t prev_lpib = 0;
  uint32_t accum = 0;
  uint32_t timeout = HDA_TONE_TRIES;
  uint32_t played_frames = 0;
  size_t i;

  if (!hda.ready || hda.stream == NULL || hda.pcm == NULL)
    return false;

  total_frames = hda_minuet_total_frames();
  total_ms = hda_minuet_total_ms();
  hda_seq_init(&seq, total_frames);

  /* Pre-fill the ring. */
  for (i = 0; i < HDA_BDL_COUNT; i++) {
    hda_render_chunk(&seq, hda.pcm + (i * HDA_CHUNK_BYTES), HDA_CHUNK_FRAMES);
    frames_generated += HDA_CHUNK_FRAMES;
  }

  cpu_memory_barrier();

  /* Clear status bits. */
  hda_write8((uint32_t)(hda.stream - hda.regs) + HDA_SD_STS, 0x1CU);

  ctl = *(volatile uint32_t *)(hda.stream + HDA_SD_CTL);
  ctl |= HDA_SD_CTL_RUN | HDA_SD_CTL_IOCE;
  *(volatile uint32_t *)(hda.stream + HDA_SD_CTL) = ctl;

  /*
   * Playback is polled from boot context. Interrupts are enabled so keyboard
   * and other device interrupts can be serviced while we wait; the loop is
   * bounded by HDA_TONE_TRIES and by the known stream length.
   */
  cpu_enable_interrupts();

  while (timeout-- != 0U) {
    uint32_t lpib = hda_stream_lpib();
    uint32_t played_bytes;
    uint32_t hw_chunk;
    uint32_t refill_chunk;
    uint32_t slot_for_generated;
    uint8_t sts;

    if (lpib < prev_lpib)
      accum += HDA_RING_BYTES;
    prev_lpib = lpib;

    played_bytes = accum + lpib;
    played_frames = played_bytes / 4U;

    hw_chunk = (lpib / HDA_CHUNK_BYTES) % HDA_BDL_COUNT;
    refill_chunk = (hw_chunk + 1U) % HDA_BDL_COUNT;
    slot_for_generated = (frames_generated / HDA_CHUNK_FRAMES) % HDA_BDL_COUNT;

    /*
     * The hardware is in hw_chunk; the other chunk is safe to refill when it
     * is the next slot we owe. This keeps the 2-entry BDL ring fed without
     * disabling interrupts or busy-waiting in a tight no-progress loop.
     */
    if (slot_for_generated == refill_chunk &&
        frames_generated < total_frames + HDA_CHUNK_FRAMES) {
      hda_render_chunk(&seq, hda.pcm + (refill_chunk * HDA_CHUNK_BYTES),
                       HDA_CHUNK_FRAMES);
      frames_generated += HDA_CHUNK_FRAMES;
    }

    sts = hda_read8((uint32_t)(hda.stream - hda.regs) + HDA_SD_STS);
    if ((sts & 0x04U) != 0U) {
      printk("atto: hda stream error sts=0x%x\n", (unsigned int)sts);
      break;
    }

    if (played_frames >= total_frames) {
      /*
       * Let the DMA drain past the last sample. The ring still contains
       * silence/tail audio we rendered; stopping after half a chunk avoids
       * cutting the final note.
       */
      if (played_frames >= total_frames + (HDA_CHUNK_FRAMES / 2U))
        break;
    }

    hda_delay_us(100);
  }

  cpu_disable_interrupts();

  ctl = *(volatile uint32_t *)(hda.stream + HDA_SD_CTL);
  ctl &= ~(HDA_SD_CTL_RUN | HDA_SD_CTL_IOCE);
  *(volatile uint32_t *)(hda.stream + HDA_SD_CTL) = ctl;

  printk("atto: hda minuet notes=%u ms=%u\n", (unsigned int)HDA_MINUET_NOTES,
         (unsigned int)total_ms);
  printk("atto: hda minuet done\n");
  return played_frames >= total_frames;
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
