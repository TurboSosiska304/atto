/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>

void console_init(void);
void console_putc(char c);
void console_write(const char *text);
bool console_try_read(char *c);

/** Inject a character into the console input queue. */
void console_inject_char(char c);

/** Poll polled input devices (USB keyboard). */
void console_poll_input(void);
