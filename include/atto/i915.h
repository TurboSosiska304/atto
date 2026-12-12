/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>

/**
 * Probe for an Intel integrated GPU (i915, Gen9) and print read-only
 * display diagnostics.
 *
 * Stage 1 only: registers are read and decoded, nothing is programmed and
 * the framebuffer is not touched. When no supported Intel GPU is present
 * the function logs a not-found marker and returns.
 *
 * \returns true when a supported device was found
 */
bool i915_init(void);

/**
 * Print a compact, bounded display diagnostic dump.
 *
 * Safe to call when no Intel GPU exists; it reports "not found".
 */
void i915_diag(void);
