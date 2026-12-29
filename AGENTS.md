# Anvil

## Positioning

Two operating systems for Arm boards, written to be read and
meant to be production-shaped, not only taught from. Anvil (`rtos/`)
is a fixed-priority pre-emptive RTOS for Cortex-M4 (STM32F4) exposed under
the FreeRTOS and AUTOSAR OS names. Bellows (`unix/`) is a Unix-style
kernel for Cortex-A7 (QEMU `virt`, then i.MX6ULL) with user mode, page
tables, processes, files and a POSIX subset. The two are separate systems
that share only the HAL, the freestanding library and the build tool; a
project uses one of them and never sees the other. Every milestone exists
to teach one mechanism in the smallest code that runs on real hardware.

## Source map

- `hal/` — the hardware abstraction: console, interrupts, time, panic,
  context switch, MMU and user-mode interfaces (`hal.h`, `mmu.h`, `user.h`),
  tickless idle (`hal_tick_sleep`, `hal_tick_wake`) with the board's
  sleep/wake hooks (`power.c`), the board's virtio-mmio devices
  (`bus.c`); no kernel code below it. `hal/arm-m/` and `hal/arm-a/` are
  the two ports.
- `lib/` — freestanding string helpers.
- `rtos/` — Anvil: `kernel/` (one file per primitive, no CPU code),
  `compat/freertos` and `compat/autosar` (thin layers in the historical
  names), `examples/` (one lesson per file), `boards/stm32f4`, `docs/`.
- `unix/` — Bellows: `kernel/` (threads, ELF loader, processes and
  scheduler, pages, files, block devices, the virtio-blk driver and the
  disk file system), `compat/posix`, `examples/` (the lesson program, `sh`, `echo`, `cat`,
  `ls`, `env`), `boards/virt`, `docs/`.
- `tools/build.rkt` — the only build entry point: build, run, test, check,
  dist (a source bundle of one track: `dist rtos --version X`).
- `docs/` — the shared manual chapter (`common.scrbl`, `hal.scrbl`),
  roadmap, ADRs, history of what was left out.

## Checks that must pass

```sh
racket tools/build.rkt check   # layering: a track includes only its own files, hal/ and lib/
racket tools/build.rkt test    # builds both tracks, boots each under QEMU, matches the output
raco scribble --html --dest build/docs rtos/docs/manual.scrbl
raco scribble --html --dest build/docs unix/docs/manual.scrbl
```

## Invariants

- Nothing under `rtos/` includes anything under `unix/`, and the other way
  round; the layering check enforces it.
- `rtos/kernel/` and `unix/kernel/` contain no CPU-specific code and no
  assembly; a port is a directory under `hal/`.
- One primitive per `.h`/`.c` pair, one lesson per file; the layering
  check enforces the include rules.
- A process that blocks in a system call has its call restarted, never
  resumed; only a call that has done nothing when it blocks may block.
- Code compiles with `-std=c2x -Wall -Wextra -Werror`; comments are in
  English, public documents are English by default with `*.zh-CN.md`
  equivalents.

## Family contract

- Author: Ji Ren (`turlamai`); source: `turlamai-labs/anvil`; license:
  MIT (see `LICENSE`). Package authorship, source and license rules:
  `tlai-product/references/policy.md` "身份与协议".
- The product names are Anvil and Bellows; "Unix" describes the
  second track's design and is never part of a product name (it is a
  trademark of The Open Group). "Anvil" alone means the RTOS (the
  repository carries its name); the pair is "Anvil and Bellows". A dist
  archive is named after the product (`anvil-X`, `bellows-X`), never
  after the profile (`unix`).
- No dependency on Rivet, Glaze, Keel or any Racket package at run time;
  the build tool needs Racket, the Arm GNU Toolchain and `qemu-system-arm`.
- Company projects never enter this repository (see the global AGENTS.md).

## Current decision

- Two tracks in one repository, each shipped on its own; see ADR 0005
  (`docs/adr/0005-two-tracks-one-repository.md`). Milestones and next
  steps: `docs/ROADMAP.md`; decisions that change scope are recorded as
  issues.
