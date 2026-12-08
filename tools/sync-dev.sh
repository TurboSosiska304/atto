#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

# Force the public dev branch to the current mainline commit.
# The dev branch is the "freshest merged code" source for other machines;
# it is not a release tag. The rolling release tag is also named dev, so
# every push below spells refs/heads/dev explicitly.

set -eu

if [ "$(git rev-parse --abbrev-ref HEAD)" != "mainline" ]; then
  echo "sync-dev: must run on the mainline branch" >&2
  exit 2
fi

git push origin refs/heads/mainline:refs/heads/dev --force
echo "sync-dev: dev now points at $(git rev-parse --short HEAD)"
