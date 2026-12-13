#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

# Reject AI attribution anywhere in the history: an author, committer,
# sign-off or co-author trailer naming a tool or model. The maintainer is the
# only identity that may appear.

set -eu

root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
cd "$root"

pattern='Claude|Anthropic|OpenAI|OpenCode|Copilot|Gemini|Atto Agent'

status=0
authors=$(git log --all --format='%an <%ae>%n%cn <%ce>' | sort -u)
if printf '%s\n' "$authors" | grep -qiE "$pattern"; then
  echo "check-ai-attribution: AI identity in author or committer:" >&2
  printf '%s\n' "$authors" | grep -iE "$pattern" >&2
  status=1
fi

trailers=$(git log --all --format='%B' | grep -iE '^(Co-authored-by|Signed-off-by|Acked-by|Reviewed-by|Tested-by):' || true)
if printf '%s\n' "$trailers" | grep -qiE "$pattern"; then
  echo "check-ai-attribution: AI identity in a commit trailer:" >&2
  printf '%s\n' "$trailers" | grep -iE "$pattern" >&2
  status=1
fi

if [ "$status" -eq 0 ]; then
  echo "check-ai-attribution: passed"
fi
exit "$status"
