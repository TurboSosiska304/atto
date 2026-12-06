/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/compiler.h>

ATTO_NORETURN void cpu_halt_forever(void);
void cpu_disable_interrupts(void);
void cpu_enable_interrupts(void);
void cpu_wait_for_interrupt(void);
