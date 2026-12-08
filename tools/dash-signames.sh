#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <output.c>" >&2
  exit 2
fi

out="$1"
tmp="$out.tmp"

cat > "$tmp" << 'C'
#include <signal.h>

#include "trap.h"

const char *const signal_names[NSIG] = {
  [0] = "EXIT",
  [SIGHUP] = "HUP",
  [SIGINT] = "INT",
  [SIGQUIT] = "QUIT",
  [SIGILL] = "ILL",
  [SIGTRAP] = "TRAP",
  [SIGABRT] = "ABRT",
  [SIGBUS] = "BUS",
  [SIGFPE] = "FPE",
  [SIGKILL] = "KILL",
  [SIGUSR1] = "USR1",
  [SIGSEGV] = "SEGV",
  [SIGUSR2] = "USR2",
  [SIGPIPE] = "PIPE",
  [SIGALRM] = "ALRM",
  [SIGTERM] = "TERM",
  [SIGCHLD] = "CHLD",
  [SIGCONT] = "CONT",
  [SIGSTOP] = "STOP",
  [SIGTSTP] = "TSTP",
  [SIGTTIN] = "TTIN",
  [SIGTTOU] = "TTOU",
  [SIGURG] = "URG",
  [SIGXCPU] = "XCPU",
  [SIGXFSZ] = "XFSZ",
  [SIGVTALRM] = "VTALRM",
  [SIGPROF] = "PROF",
  [SIGWINCH] = "WINCH",
  [SIGSYS] = "SYS",
};
C

mv "$tmp" "$out"
