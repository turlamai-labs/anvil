# Anvil

**English** · [简体中文](README.zh-CN.md)

A two-profile teaching operating system that runs on real hardware: an RTOS
for Cortex-M4 boards and a Unix-style kernel for Cortex-A7 boards, built from
one tree with one hardware abstraction layer.

**Status: RTOS milestone M4 complete, Unix milestone M9 complete.** Both
profiles build with `-std=c2x -Wall -Wextra -Werror` and boot under QEMU.
The RTOS runs a fixed-priority pre-emptive scheduler with FPU-aware context
switches, counting semaphores, priority-inheriting mutexes, queues, event
groups and fixed-size memory pools, and offers them under the FreeRTOS
names through `rtos/compat/freertos` and under the AUTOSAR OS names through
`rtos/compat/autosar`. The Unix profile boots user programs from a ROM file
system with processes (fork with copy on write, execve with arguments,
waitpid), a round-robin scheduler with preemption, pipes, a writable RAM
file system, `mmap`, `sbrk`, `select` and a small shell, reached through
`unix/compat/posix`. No board is qualified yet; the first targets are STM32F4
(rtos) and i.MX6ULL (unix).

## First boot

Requirements: Racket, Arm GNU Toolchain (`arm-none-eabi-gcc`), `qemu-system-arm`.

```
racket tools/build.rkt build rtos
racket tools/build.rkt run   rtos
racket tools/build.rkt test
```

`tools/build.rkt` is the only build entry point. It finds the toolchain on
`PATH` or in the Windows installer locations, compiles, links, runs QEMU and
checks that each profile prints what it should.

## Two kernels, one HAL

| Profile | CPU | QEMU machine | Real board |
|---|---|---|---|
| `rtos` | Cortex-M4 | `netduinoplus2` | STM32F4 |
| `unix` | Cortex-A7 | `virt` (GICv2, generic timer) | i.MX6ULL |

```
hal/         HAL: console, interrupts, time, panic, context switch; MMU and user-mode interfaces
hal/arm-m/   Cortex-M startup, SysTick, PendSV port
hal/arm-a/   Cortex-A startup, exception stubs, GICv2, generic timer, MMU
boards/      board drivers and linker scripts
rtos/kernel  task, scheduler, tick, wait lists, one file per primitive (no CPU code)
unix/kernel  kernel threads, ELF loader, processes (fork with copy on write, execve, waitpid) with a round-robin scheduler (time slices, blocking wait, tick preemption), files (devices, VFS with directories, ROM fs, RAM fs, pipes), mmap, sbrk, select
examples/    one lesson per file; the profile entry point lives here too
compat/      FreeRTOS layer in FreeRTOS's header layout, AUTOSAR OS layer (one file per concept); POSIX layer (unistd, fcntl, pthread, sys/mman)
lib/         freestanding string helpers
tools/       Racket build tool
docs/        roadmap, ADRs, HISTORY, Scribble manual
```

Each directory may include only what the layers beneath it provide:
`kernel/` sees the HAL interface and nothing about a CPU or a board,
`boards/` never reaches into another board, and `examples/` is the only
place that combines kernel, board and HAL. `racket tools/build.rkt check`
enforces this; `test` runs it before compiling.

## Scope and limits

| Area | Current evidence | Boundary |
|---|---|---|
| rtos boot | QEMU netduinoplus2, USART1 console | Clock tree (PLL) not configured; HSI only |
| rtos scheduler | Fixed priorities, round-robin slices, `k_sleep`, PendSV with FPU frame | No tickless idle |
| rtos sync | Semaphores, priority-inheriting mutexes, queues, event groups, memory pools, tick timeouts, ISR-safe gives, interrupt registration | No software timers yet (M5) |
| rtos compat | `rtos/compat/freertos`: tasks, queues, semaphores, mutexes, event groups, static allocation only | No software timers, no stream buffers, no recursive mutex (by design) |
| rtos compat | `rtos/compat/autosar`: declared tasks, events, resources, alarms, spinlocks, interrupt control, hooks, X-macro configuration | No schedule tables, no multiple activations, no per-switch hooks |
| unix boot | QEMU virt, PL011 console, generic counter as time base | Programs run as processes (M6), not linked into the image |
| unix interrupts | GICv2 distributor and CPU interface, generic timer tick, software-generated interrupts, handler registration | Handlers do not nest; no threads to wake yet |
| unix memory | Kernel in the high half (TTBR1), bootstrap table in `startup.S`, 1 MB sections, RAM and device attributes, aborts report the fault address (ADR 0004); user tables map 4 KB pages through level-2 tables from a HAL pool (`HAL_MMU_L2_TABLES`) | No huge pages, no ASIDs (a switch is a TLB flush) |
| unix user mode | A program in the low half with its own TTBR0 table and unprivileged CPU mode, `svc` system calls in and out, a user fault stops the program and the kernel continues | No copy-on-write (M8) |
| unix ELF | Programs are ELF files built apart from the kernel (`unix/boards/virt/user.ld`); `k_elf_load` parses, the kernel maps the segment page by page (`k_page`) and copies | No dynamic linking |
| unix processes | Up to eight processes with an address space each, fork (copy on write: shared pages read-only, the first write copies one 4 KB page), wait, exit, zombies reaped by the parent, `waitpid` for any child, exec from a file with an argument vector (`execve`), sleep for a number of ticks, `mmap` of zeroed pages, `sbrk` (pages on demand), threads as processes sharing one address space (`k_space`), pipes as file vnodes (`k_pipe`: a read on an empty one blocks until a write or the last write end closes, which is the end of the file; a write to one nobody reads is refused), dup, dup2, `select` over a set of descriptors, a two-program shell (`/bin/sh` runs `/bin/echo`); a count of tables per page (`k_page.c`) | No priorities, no file-backed `mmap`, no mutex (no two threads run at once), the shell has no quotes, redirection or pipes |
| unix posix | `unix/compat/posix`: `unistd.h`, `fcntl.h`, `pthread.h`, `sys/mman.h`, `sys/select.h`: static inline calls on the system calls (open, read, write, close, dup, dup2, pipe, fork, waitpid, getpid, execv, sbrk, sleep, mmap, select, pthread_create/join/exit) | No errno, no detached threads, no `select` timeout |
| unix scheduling | Round-robin loop over the RUNNING processes (`k_proc_run`), a process yields or blocks in wait for a child that still runs (`K_SYS_YIELD`, `K_SYS_WAIT`, state BLOCKED), the tick interrupt preempts a process after two ticks (`hal_user_preempt`), tick count as a system call (`K_SYS_TICKS`) | No priorities, no sleep, no timers that wake a process (M8) |
| unix files | Character devices (`k_dev`, the console as `/dev/console`), paths resolved one component at a time by the file system that owns them (`k_vfs`), directories listed by a read (`k_vfs_readdir`), open file descriptions shared by descriptors across fork (`k_file`), a ROM file system at `/bin` with directories as records of records that the build tool packs and `exec` loads from, a writable RAM file system at `/tmp` (`k_ramfs`, files as pages, `K_OPEN_CREAT`) | No "." and "..", no unlink, no disk (M8) |
| unix threads | Cooperative round-robin kernel threads over a static array, caller-provided stacks, stack swap in assembly (`hal_ctx_switch`) | No pre-emption (timer-driven yield next) |
| Build | `tools/build.rkt build/run/test` on Windows | CI runs the same test on Linux |
| Hardware | None | Bring-up planned for STM32F4 and i.MX6ULL |

## Direction

The kernels carry no legacy: modern C, static allocation only, no CPU code
outside `hal/` and `boards/`, no make or shell scripts. Historical API shapes
live only in `compat/`, each with a note on why it looks that way. See
[roadmap](docs/ROADMAP.md), [design decisions](docs/adr/0001-two-kernel-profiles.md)
and [what was left out](docs/HISTORY.md).

[Kiln](https://github.com/turlamai-labs/kiln), the Racket-to-Cortex-M4
compiler, is a separate project; a later milestone may let it target the anvil
RTOS.

## Contribute

Use [Issues](https://github.com/turlamai-labs/anvil/issues) and see
[CONTRIBUTING](CONTRIBUTING.md) and [SECURITY](SECURITY.md).

[MIT](LICENSE).
