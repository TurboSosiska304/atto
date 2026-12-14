#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

# Reject copyleft and advertising-clause code outside the vendored trees, and
# require every vendored tree to carry a notice. The kernel and the in-tree
# userland must stay MPL-2.0 compatible.

set -eu

root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
cd "$root"

forbidden='GNU (General|Lesser|Affero) Public License|SPDX-License-Identifier: *(GPL|AGPL|LGPL)|Advertising materials mentioning features'

files=$(git ls-files '*.c' '*.h' '*.S' '*.s' '*.rs' |
  grep -v -E '^(external/|third_party/|drivers/third_party/|userland/(musl|dash|makefs|fsck_msdosfs|bearssl|toybox)/)' || true)

status=0
for file in $files; do
  if head -n 40 "$file" | grep -qiE "$forbidden"; then
    echo "license-audit: forbidden licence text in $file" >&2
    status=1
  fi
done

for dir in drivers/third_party/* userland/musl userland/dash \
  userland/makefs userland/fsck_msdosfs userland/toybox userland/bearssl; do
  [ -d "$dir" ] || continue
  if ! ls "$dir" | grep -qiE '^(readme\.atto|copying|licen[cs]e)'; then
    echo "license-audit: no licence or README.atto in $dir" >&2
    status=1
  fi
done

if [ "$status" -eq 0 ]; then
  echo "license-audit: passed"
fi
exit "$status"
