/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

struct ps2_mouse_event {
  int16_t dx;
  int16_t dy;
  uint8_t buttons;
  bool left;
  bool right;
  bool middle;
};

/** Initialize the PS/2 AUX mouse/touchpad device. */
bool ps2_mouse_init(void);

/** Poll the controller for AUX mouse bytes. */
void ps2_mouse_poll(void);

/** Handle a raw byte received from the AUX port. */
void ps2_mouse_handle_byte(uint8_t data);

/** Dequeue one decoded mouse event. */
bool ps2_mouse_poll_event(struct ps2_mouse_event *event);

/** Register /dev/input/mouse0 after VFS is initialized. */
void ps2_mouse_register_dev(void);
