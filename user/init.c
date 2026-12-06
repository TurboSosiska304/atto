/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

int main(int argc, char **argv, char **envp) {
  static char *sh_argv[] = {(char *)"/bin/sh", NULL};
  static const char banner[] = "atto init: starting /bin/sh\n";
  static const char err[] = "atto init: exec /bin/sh failed\n";

  (void)argc;
  (void)argv;
  (void)envp;
  write(1, banner, sizeof(banner) - 1);
  execve("/bin/sh", sh_argv, NULL);
  write(1, err, sizeof(err) - 1);
  return 1;
}
