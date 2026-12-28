# Contributing

**English** · [简体中文](CONTRIBUTING.zh-CN.md)

## Ground rules

- Read `docs/adr/` before changing a design that has an ADR. If the decision
  changes, write a new ADR that supersedes the old one instead of editing
  history.
- Read `docs/HISTORY.md` before adding anything "for compatibility". The
  kernels do not carry legacy; `compat/` is the only place it may live, and
  every wart there needs a comment explaining it.
- `kernel/` contains no CPU-specific code: no inline assembly, no register
  addresses, no `#ifdef` for a board. Put those in `hal/` or `boards/`.
- C is compiled with `-std=c2x -Wall -Wextra -Werror`. A warning is a failed
  build. Use `<stdint.h>` types and `<inttypes.h>` format macros.
- The build system is `tools/build.rkt`. Do not add make, cmake, Python or
  shell scripts; extend the Racket tool instead.

## Workflow

1. Open an issue describing the change and its milestone (see
   `docs/ROADMAP.md`).
2. Branch from `main`, make the change with a test.
3. For kernel changes, add or update a smoke-test expectation in
   `tools/build.rkt` so `racket tools/build.rkt test` exercises the new
   behaviour under QEMU.
4. For documentation changes, keep the English manual as the source of truth
   and update `README.zh-CN.md` when the README changes.
5. Open a pull request. CI must pass before merge.

## Commit messages

Subject line in the imperative, 72 characters or fewer, with the milestone or
area as a prefix when useful (`M2: ...`, `hal: ...`). The body explains why,
not what.

## Reports

Include the output of `racket tools/build.rkt test`, the QEMU version and,
for hardware, the board and the clock configuration. Redact anything
company-confidential before posting.
