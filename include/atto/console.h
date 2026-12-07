/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>

struct boot_info;

void console_init(const struct boot_info *info);
void console_putc(char c);
void console_write(const char *text);
bool console_try_read(char *c);
int console_read(char *c, bool nonblock);

/** Inject a character into the console input queue. */
void console_inject_char(char c);

/** Poll polled input devices (PS/2 and USB keyboard). */
void console_poll_input(void);
