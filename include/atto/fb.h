/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/boot.h>

#include <stdbool.h>
#include <stdint.h>

/**
 * Initialize the framebuffer text console.
 *
 * The framebuffer uses a 8x16 cell with a public-domain 8x8 font scaled
 * vertically. Returns false when the mode is missing or unsupported.
 */
bool fb_init(const struct boot_framebuffer *framebuffer);

bool fb_available(void);
void fb_clear(void);
void fb_putc(char c);
void fb_write(const char *text);
