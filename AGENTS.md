# Anvil

## Positioning

A teaching operating system that is also meant to be production-shaped:
one tree, two profiles, one HAL. The `rtos` profile is a fixed-priority
pre-emptive RTOS for Cortex-M4 (STM32F4) exposed under the FreeRTOS and
AUTOSAR OS names; the `unix` profile is a Unix-style kernel for
Cortex-A7 (QEMU `virt`, then i.MX6ULL) with user mode, page tables,
processes, files and a POSIX subset. It does not aim to be a certified
or a general-purpose kernel: every milestone exists to teach one
mechanism in the smallest code that runs on real hardware. It is not yet
used by another product; it is the reference target for the family's
C and bare-metal work.

## Source map

- `hal/` — the hardware abstraction: console, interrupts, time, panic,
  context switch, MMU and user-mode interfaces (`hal.h`, `mmu.h`); no
  kernel code below it.
- `hal/arm-m/`, `hal/arm-a/` — the two ports (Cortex-M with SysTick and
  PendSV; Cortex-A with GICv2, generic timer, page tables).
- `boards/` — board drivers and linker scripts (`stm32f4`, `virt`).
- `kernel/rtos/` — one file per primitive (scheduler, tick, semaphores,
  mutexes with priority inheritance, queues, event groups, pools);
  no CPU code.
- `kernel/unix/` — kernel threads, ELF loader, processes and scheduler,
  pages and copy on write, files (devices, VFS, ROM fs, RAM fs, pipes),
  user memory; one file per concept.
- `compat/` — FreeRTOS, AUTOSAR OS and POSIX layers as thin headers.
- `examples/` — one lesson per file; the entry point of each profile.
- `tools/build.rkt` — the only build entry point: build, run, test, check.
- `docs/` — the manual (`manual.scrbl`), roadmap, ADRs, history of what
  was left out.

## Checks that must pass

```sh
racket tools/build.rkt check   # layering: kernel/ includes only kernel/, hal/hal.h, hal/mmu.h, lib/
racket tools/build.rkt test    # builds both profiles, boots each under QEMU, matches the output
raco scribble --html --dest build/docs docs/manual.scrbl
```

## Invariants

- `kernel/` contains no CPU-specific code and no assembly; a port is a
  directory under `hal/`.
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
- No dependency on Rivet, Glaze, Keel or any Racket package at run time;
  the build tool needs Racket, the Arm GNU Toolchain and `qemu-system-arm`.
- Company projects never enter this repository (see the global AGENTS.md).

## Current decision

- Milestones and the next steps: `docs/ROADMAP.md`; architecture decisions
  in `docs/adr/`. Decisions that change scope are recorded as issues.
