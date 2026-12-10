/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/net80211_rust.h>
#include <atto/printk.h>

void net80211_rust_log_version(void) {
  uint32_t version = net80211_rust_version();

  printk("atto: net80211 rust leaf version %u\n", (unsigned int)version);
}
