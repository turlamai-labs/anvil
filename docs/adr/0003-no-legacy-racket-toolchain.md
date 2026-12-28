# ADR 0003: No legacy by default; Racket is the build language

Status: accepted

## Context

The project has no users to migrate and no compatibility promise to keep.
Every piece of historical baggage added "for realism" is code a reader must
understand without learning anything transferable.

## Decision

1. The kernels are written in modern C (`-std=c2x`, `-Wall -Wextra -Werror`)
   with static allocation only, `<stdint.h>` types, and no CPU-specific
   code outside `hal/` and `boards/`.
2. `tools/build.rkt`, written in Racket, is the only build entry point. It
   compiles with the Arm GNU toolchain, links, runs QEMU and runs the smoke
   tests. There is no make, cmake, autotools or shell script in the
   repository.
3. `docs/HISTORY.md` lists every deliberate omission and why. The `compat/`
   layers are the only place where historical API shapes are reproduced,
   each with an explanation.

## Consequences

- A reader can trust that every line in `kernel/` exists because the design
  needs it.
- The build tool is one language and one file; it discovers the toolchain on
  PATH or in the Windows installer locations.
- Toolchain discovery on Windows uses `for/or` over the installer
  directories, because `for/first` returns the first iteration's result even
  when it is `#f`.
