# CI and release tags

atto has three different kinds of verification. They must not be confused.

## Per-push and pull request

- Debug build.
- Boot smoke and the shell check.
- SMP boot checks with 1 and 4 CPUs, plus the shell under 4 CPUs.
- POSIX wait/select, pthread, static musl, and SSE context checks.
- Host unit tests (`tools/unit-test.sh`, no QEMU/root/network).
- Static analysis on changed files.
- Fast network checks that do not require root.

A pull request must not merge with a red per-push job.

## Nightly development build

Runs on GitHub Actions at **00:00 MSK** every night.

- Build everything in the tree.
- Full Debug QEMU matrix.
- L2 IPv4 and IPv6 for virtio-net and e1000.
- The one-hour SMP stress run.

On success the nightly job moves the rolling **`dev`** tag to the tested
commit and publishes the development artifacts under that tag. `dev` is not
a release: it has no stability promise, changelog, or release gate.

If the nightly build fails:

- `dev` is not moved and no new development artifacts are published;
- the failure waits for triage on the next day;
- it does not block normal development or subagent commits;
- the previous `dev` tag remains available.

## Release candidates and releases

A release candidate or a major release reruns the full gate, including the
one-hour SMP stress, before tagging. Release tags are immutable
`vMAJOR.MINOR.PATCH` tags. The `dev` tag never stands in for a release tag.

## Subagents during development

Subagents do not run the nightly job or the one-hour stress. They run the
short checks relevant to their change and report the exact commands. The
orchestrator is responsible for the nightly result and for escalating a
failure the next day.


## dev branch

`mainline` is the release branch. The `dev` branch is force-updated to the
current `mainline` commit on every push by `.github/workflows/dev-sync.yml`
(or manually with `tools/sync-dev.sh`). It is the "freshest merged code"
source for other machines. The rolling prerelease tag is also named `dev`;
the workflow and script always spell `refs/heads/dev` so the branch and tag do
not get confused.
