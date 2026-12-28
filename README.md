# turlamai-os (working name)

A two-profile teaching operating system that runs on real hardware.

- **`rtos` profile** — a fixed-priority pre-emptive real-time kernel for Cortex-M.
  Target: STM32F4 (Cortex-M4). QEMU: `netduinoplus2`.
- **`unix` profile** — a paged, multi-process Unix-style kernel for Cortex-A.
  Target: i.MX6ULL (Cortex-A7). QEMU: `raspi2b` (same CPU core).

Both kernels share one hardware abstraction layer and one build system. The goal is
that finishing the guides teaches the *mechanics* of both an RTOS and Linux, and the
compatibility layers (`compat/freertos`, `compat/posix`) map those mechanics onto the
APIs used in industry.

## Layout

```
hal/        hardware abstraction: console, interrupts, time, panic
hal/arm-m/  Cortex-M startup, SysTick, ARMv7-M primitives
hal/arm-a/  Cortex-A startup, ARMv7-A primitives
boards/     board drivers + linker scripts (stm32f4, raspi2, imx6ull)
kernel/rtos   task, scheduler, tick, PendSV context switch
kernel/unix   kernel main, (later) page tables, processes, ELF, syscalls, VFS
compat/     FreeRTOS and POSIX compatibility layers
lib/        freestanding libc subset
tools/      Racket build / run / test (replaces make + shell scripts)
docs/       roadmap, ADRs, Scribble manuals
```

## Build and run

Requirements: Racket, Arm GNU Toolchain (`arm-none-eabi-gcc`), `qemu-system-arm`.

```
racket tools/build.rkt build rtos
racket tools/build.rkt run   rtos
racket tools/build.rkt build unix
racket tools/build.rkt run   unix
racket tools/build.rkt test          # boot both profiles under QEMU, check output
```

`tools/build.rkt` discovers `arm-none-eabi-gcc` and `qemu-system-arm` on `PATH`,
and also in the default winget install locations on Windows. Override with
`--toolchain-bin <dir>` or `--qemu-bin <dir>`.

## Status

See `docs/ROADMAP.md`. Milestone M1 is complete: both profiles build with
`-std=c2x -Wall -Wextra -Werror` and boot under QEMU. The RTOS runs a
fixed-priority pre-emptive scheduler with FPU-aware context switches; the
Unix profile boots a Cortex-A7 and reports uptime.

Design decisions: `docs/adr/`. Deliberate omissions: `docs/HISTORY.md`.

## License

MIT. See `LICENSE`.
