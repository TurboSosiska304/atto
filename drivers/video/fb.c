/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/fb.h>
#include <atto/printk.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FONT_WIDTH 8
#define FONT_HEIGHT 16
#define FRAMEBUFFER_RGB 1

extern const uint8_t atto_font8x8[128][8];

struct framebuffer {
  uint8_t *address;
  uint32_t width;
  uint32_t height;
  uint32_t pitch;
  uint16_t bpp;
  uint8_t red_mask_size;
  uint8_t red_mask_shift;
  uint8_t green_mask_size;
  uint8_t green_mask_shift;
  uint8_t blue_mask_size;
  uint8_t blue_mask_shift;
  uint32_t columns;
  uint32_t rows;
  uint32_t cursor_x;
  uint32_t cursor_y;
  uint32_t foreground;
  uint32_t background;
  bool ready;
};

static struct framebuffer framebuffer;

static uint32_t pack_color(uint8_t red, uint8_t green, uint8_t blue) {
  uint32_t value = 0;

  if (framebuffer.red_mask_size != 0) {
    value |= ((uint32_t)(red >> (8 - framebuffer.red_mask_size)) &
              ((1U << framebuffer.red_mask_size) - 1U))
             << framebuffer.red_mask_shift;
  }
  if (framebuffer.green_mask_size != 0) {
    value |= ((uint32_t)(green >> (8 - framebuffer.green_mask_size)) &
              ((1U << framebuffer.green_mask_size) - 1U))
             << framebuffer.green_mask_shift;
  }
  if (framebuffer.blue_mask_size != 0) {
    value |= ((uint32_t)(blue >> (8 - framebuffer.blue_mask_size)) &
              ((1U << framebuffer.blue_mask_size) - 1U))
             << framebuffer.blue_mask_shift;
  }

  return value;
}

static void put_pixel(uint32_t x, uint32_t y, uint32_t color) {
  uint8_t *row;

  if (!framebuffer.ready || x >= framebuffer.width || y >= framebuffer.height)
    return;

  row = framebuffer.address + (uint64_t)y * framebuffer.pitch;

  switch (framebuffer.bpp) {
  case 32:
    *(uint32_t *)(row + (uint64_t)x * 4) = color;
    break;
  case 24:
    row[x * 3 + 0] = (uint8_t)(color & 0xffU);
    row[x * 3 + 1] = (uint8_t)((color >> 8) & 0xffU);
    row[x * 3 + 2] = (uint8_t)((color >> 16) & 0xffU);
    break;
  case 16:
    *(uint16_t *)(row + (uint64_t)x * 2) = (uint16_t)color;
    break;
  default:
    break;
  }
}

static void fill_rect(uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                      uint32_t color) {
  uint32_t row;
  uint32_t column;

  for (row = 0; row < height; row++) {
    for (column = 0; column < width; column++)
      put_pixel(x + column, y + row, color);
  }
}

static void erase_cursor(void) {
  if (!framebuffer.ready)
    return;

  fill_rect(framebuffer.cursor_x * FONT_WIDTH,
            framebuffer.cursor_y * FONT_HEIGHT + FONT_HEIGHT - 2, FONT_WIDTH, 2,
            framebuffer.background);
}

static void draw_cursor(void) {
  if (!framebuffer.ready || framebuffer.cursor_x >= framebuffer.columns ||
      framebuffer.cursor_y >= framebuffer.rows)
    return;

  fill_rect(framebuffer.cursor_x * FONT_WIDTH,
            framebuffer.cursor_y * FONT_HEIGHT + FONT_HEIGHT - 2, FONT_WIDTH, 2,
            framebuffer.foreground);
}

static void draw_glyph(uint32_t x, uint32_t y, char c) {
  const uint8_t *glyph;
  uint32_t row;
  uint32_t column;
  uint8_t character = (uint8_t)c;

  if (character < 32 || character > 126)
    character = '?';
  glyph = atto_font8x8[character];

  for (row = 0; row < 8; row++) {
    uint8_t bits = glyph[row];

    for (column = 0; column < 8; column++) {
      uint32_t color = (bits & (uint8_t)(1U << column))
                           ? framebuffer.foreground
                           : framebuffer.background;

      put_pixel(x + column, y + row * 2, color);
      put_pixel(x + column, y + row * 2 + 1, color);
    }
  }
}

static void scroll(void) {
  if (framebuffer.rows <= 1 || framebuffer.height <= FONT_HEIGHT)
    return;

  memmove(framebuffer.address,
          framebuffer.address + (uint64_t)FONT_HEIGHT * framebuffer.pitch,
          (size_t)framebuffer.pitch * (framebuffer.height - FONT_HEIGHT));
  fill_rect(0, framebuffer.height - FONT_HEIGHT, framebuffer.width, FONT_HEIGHT,
            framebuffer.background);
}

static void newline(void) {
  framebuffer.cursor_x = 0;
  framebuffer.cursor_y++;
  if (framebuffer.cursor_y >= framebuffer.rows) {
    scroll();
    framebuffer.cursor_y = framebuffer.rows - 1;
  }
}

bool fb_init(const struct boot_framebuffer *info) {
  uint64_t minimum_pitch;

  if (info == NULL || info->address == NULL || info->width == 0 ||
      info->height == 0 || info->pitch == 0 || info->bpp < 16 ||
      info->bpp > 32 || info->memory_model != FRAMEBUFFER_RGB)
    return false;
  if (info->width > UINT32_MAX || info->height > UINT32_MAX ||
      info->pitch > UINT32_MAX)
    return false;
  if (info->red_mask_size == 0 || info->green_mask_size == 0 ||
      info->blue_mask_size == 0)
    return false;

  minimum_pitch = info->width * ((info->bpp + 7U) / 8U);
  if (info->pitch < minimum_pitch)
    return false;

  framebuffer.address = info->address;
  framebuffer.width = (uint32_t)info->width;
  framebuffer.height = (uint32_t)info->height;
  framebuffer.pitch = (uint32_t)info->pitch;
  framebuffer.bpp = info->bpp;
  framebuffer.red_mask_size = info->red_mask_size;
  framebuffer.red_mask_shift = info->red_mask_shift;
  framebuffer.green_mask_size = info->green_mask_size;
  framebuffer.green_mask_shift = info->green_mask_shift;
  framebuffer.blue_mask_size = info->blue_mask_size;
  framebuffer.blue_mask_shift = info->blue_mask_shift;
  framebuffer.columns = framebuffer.width / FONT_WIDTH;
  framebuffer.rows = framebuffer.height / FONT_HEIGHT;
  framebuffer.cursor_x = 0;
  framebuffer.cursor_y = 0;
  framebuffer.foreground = pack_color(0xe0, 0xe0, 0xe0);
  framebuffer.background = pack_color(0x10, 0x10, 0x28);

  if (framebuffer.columns == 0 || framebuffer.rows == 0)
    return false;

  framebuffer.ready = true;
  fb_clear();
  printk("atto: framebuffer %ux%u %ubpp pitch=%u\n",
         (unsigned int)framebuffer.width, (unsigned int)framebuffer.height,
         (unsigned int)framebuffer.bpp, (unsigned int)framebuffer.pitch);
  return true;
}

bool fb_available(void) {
  return framebuffer.ready;
}

void fb_clear(void) {
  if (!framebuffer.ready)
    return;

  fill_rect(0, 0, framebuffer.width, framebuffer.height,
            framebuffer.background);
  framebuffer.cursor_x = 0;
  framebuffer.cursor_y = 0;
  draw_cursor();
}

void fb_putc(char c) {
  if (!framebuffer.ready)
    return;

  erase_cursor();

  switch (c) {
  case '\n':
    newline();
    break;
  case '\r':
    framebuffer.cursor_x = 0;
    break;
  case '\b':
    if (framebuffer.cursor_x > 0) {
      framebuffer.cursor_x--;
      draw_glyph(framebuffer.cursor_x * FONT_WIDTH,
                 framebuffer.cursor_y * FONT_HEIGHT, ' ');
    }
    break;
  case '\t':
    do {
      draw_glyph(framebuffer.cursor_x * FONT_WIDTH,
                 framebuffer.cursor_y * FONT_HEIGHT, ' ');
      framebuffer.cursor_x++;
      if (framebuffer.cursor_x >= framebuffer.columns)
        newline();
    } while ((framebuffer.cursor_x % 8) != 0);
    break;
  default:
    draw_glyph(framebuffer.cursor_x * FONT_WIDTH,
               framebuffer.cursor_y * FONT_HEIGHT, c);
    framebuffer.cursor_x++;
    if (framebuffer.cursor_x >= framebuffer.columns)
      newline();
    break;
  }

  draw_cursor();
}

void fb_write(const char *text) {
  if (text == NULL)
    return;

  while (*text != '\0') {
    fb_putc(*text);
    text++;
  }
}
