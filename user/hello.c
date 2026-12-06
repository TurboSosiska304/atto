/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static void write_str(const char *s) {
  write(1, s, strlen(s));
}

int main(int argc, char **argv, char **envp) {
  static const char msg[] = "hello from /bin/hello\n";
  int i;

  (void)envp;
  if (argc > 1) {
    write_str("hello args:");
    for (i = 1; i < argc; i++) {
      write_str(" ");
      if (argv[i] != NULL)
        write_str(argv[i]);
    }
    write_str("\n");
  }
  write(1, msg, sizeof(msg) - 1);
  return 0;
}
