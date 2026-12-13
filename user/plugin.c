/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

static volatile int plugin_ctor_ran;
static volatile int plugin_dtor_ran;

__attribute__((constructor)) static void plugin_init(void) {
  plugin_ctor_ran = 1;
}

__attribute__((destructor)) static void plugin_fini(void) {
  plugin_dtor_ran = 1;
}

int plugin_ctor_state(void) {
  return plugin_ctor_ran;
}

int plugin_add(int a, int b) {
  return a + b;
}

const char *plugin_name(void) {
  return "atto-plugin";
}
