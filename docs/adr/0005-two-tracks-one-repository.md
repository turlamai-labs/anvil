# ADR 0005: Two tracks in one repository, each shipped on its own

Status: accepted

## Context

Anvil holds two kernels that share a HAL: the RTOS for Cortex-M4 and the
Unix-style kernel for Cortex-A7. Until now the tree was laid out by kind of
code (`kernel/rtos`, `kernel/unix`, `examples/rtos`, `examples/unix`,
`compat/...`, `boards/...`) and one manual interleaved the chapters of both.
Three problems followed:

- A learner opening `kernel/` or the manual had to sort RTOS from Unix
  material on every page.
- A project that wants only the RTOS would have copied both kernels.
- The second kernel had no name of its own; calling it "Unix" is not
  available as a product name.

Splitting the repository was considered and rejected: the HAL, the library,
the build tool and the QEMU test are shared, and one CI run proves that a
HAL change keeps both kernels working. Two repositories would duplicate or
cross-pin all of that for a one-person project.

## Decision

- The tree is laid out by track: `rtos/` and `unix/` each hold their
  kernel, compatibility layers, examples, board files and manual. Only
  `hal/`, `lib/`, `tools/` and `docs/` (the shared manual chapter, roadmap,
  ADRs) are shared.
- Nothing under one track includes anything under the other; the layering
  check enforces it, so the shared boundary is a tested rule, not a
  convention.
- The products are named Anvil RTOS and Bellows. "Unix" describes the
  design of the second track and never appears in a product name.
- Each track is distributed on its own as a source bundle
  (`racket tools/build.rkt dist <track>`), so a project that uses one
  system never receives the other.

## Consequences

- A reader enters one directory and stays there; the two manuals share one
  opening chapter (kernel versus operating system, reading order).
- Moving a file between tracks is a reviewed change that the layering
  check will refuse unless the include rules change with it.
- If one track ever needs its own release cadence or name space, it can
  move out of the repository with its directory as the boundary; nothing
  in `hal/`, `lib/` or `tools/` needs to be split first.
