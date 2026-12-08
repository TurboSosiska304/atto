/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>

/**
 * Probe and initialize a virtio-gpu PCI device.
 *
 * Brings up one scanout, draws a test pattern, and programs a hardware cursor.
 * When no boot framebuffer console is active, the scanout is registered as the
 * kernel framebuffer console.
 *
 * \returns true when a device was initialized
 */
bool virtio_gpu_init(void);
