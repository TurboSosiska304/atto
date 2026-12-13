# atto workspace notes

atto is a standalone project. Keep it self-contained.

## Commit identity

Every commit is authored, committed and signed off by the human maintainer
(the GitHub account that owns the repository), never by an agent, tool,
model or service identity. Before committing, check that `git config
user.name` and `user.email` are the maintainer identity; if they are not,
stop and ask instead of committing.

Never add `Co-authored-by` trailers that name an AI tool or model (Claude,
Anthropic, OpenAI, OpenCode, Copilot, Gemini, ...). The trailer block contains
only the maintainer's `Signed-off-by`.

CI runs `tools/check-ai-attribution.sh` over the whole history and rejects a
push that reintroduces an AI author, committer or trailer. The repository
also ships a commit-msg hook in `.githooks/`; enable it with
`git config core.hooksPath .githooks`.

## Branch workflow

`dev` is the integration branch. Every feature, fix and documentation change
lands on `dev` first, through a topic branch or worktree created from `dev`.
`mainline` is the release branch: merge `dev` into `mainline` only when the
release gate is being closed, then tag the release there. Never push a
feature commit directly to `mainline`.

CI runs on both branches. The nightly job builds `dev`; `mainline` stays at
the last release commit until the next gate.

## Delegation

- Up to three subagents may run concurrently.
- Use the project agents in `.opencode/agents/`; they are configured with
  free `opencode-go` models (`iceman-contributor-free` and
  `subq-savant-1.4-free`).
- Run delegated work in a Git worktree under `.worktrees/`, never directly in
  the primary checkout. Create the worktree before launching the subagent.
- Subagents must not spawn further subagents.

## Build and test

- Build out of tree with CMake and Ninja.
- Boot the kernel in QEMU with the serial console on stdio.
- Treat compiler warnings as errors.
- Rust is limited to leaf modules behind a C ABI. Keep the kernel at least 80%
  C outside assembly and build files.

## Style

- Follow `CONTRIBUTING.md` and `Documentation/coding-style.md`.
- C11, two-space indentation, `/* ... */` comments, `snake_case`, 80 columns.
- Every new source file starts with the MPL-2.0 notice.
