/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

int printk(const char *fmt, ...);

int atto_module_init(void) {
  printk("ao_hello: init ok\n");
  return 0;
}

void atto_module_exit(void) {
  printk("ao_hello: exit ok\n");
}
