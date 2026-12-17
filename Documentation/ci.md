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
- 0.6 ecosystem checks: TLS certificate/entropy scenarios, local and HTTPS
  `.apkg` repositories, multiplexing, namespaces/cgroup limits, and the
  dash/Toybox/`fsck_msdosfs` compatibility suite.
- ext3/ext4 filesystem checks.
- A separate `debug-image` job builds with `ATTO_DEBUG_IMAGE=ON` and runs the
  KASAN-like, lockdep-like, tracepoint, fault-injection and debugfs checks.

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

The weekly/manual `soak.yml` workflow runs the 4-CPU wall-controlled soak
within the GitHub-hosted 6-hour job limit (default 240 load + 60 idle
minutes). The full 8-hour loaded 0.6.0 soak gate is run locally or on a
self-hosted runner; see `Documentation/soak.md`.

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

`dev` is the integration branch. Features, fixes and documentation land there
first; CI runs on every push. `mainline` is the release branch and receives a
merge from `dev` only when the release gate is closed. Nightly checks out
`dev`, and the rolling prerelease tag is named `dev`; workflows spell
`refs/heads/dev` explicitly so the branch and tag do not get confused.
