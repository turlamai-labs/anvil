# Anvil

**English** · [简体中文](README.zh-CN.md)

Two operating systems for Arm boards, built from one tree with one
hardware abstraction layer and meant for real hardware, not only for
reading:

- **Anvil** (`rtos/`) — a fixed-priority pre-emptive RTOS for
  Cortex-M4 microcontrollers, also callable under the FreeRTOS and
  AUTOSAR OS names.
- **Bellows** (`unix/`) — a Unix-style kernel for Cortex-A7 application
  processors: user mode, page tables, processes, files, pipes, a shell.

The two are separate systems that share only the HAL, the freestanding
library and the build tool. Pick one directory and stay in it: each
track holds its own kernel, compatibility layers, examples, board files
and manual. The repository carries the name of the first system; "Anvil"
alone means the RTOS, "Anvil and Bellows" the pair.

**Status: Anvil milestone M6 complete, Bellows milestone M31 complete.**
Both tracks build with `-std=c2x -Wall -Wextra -Werror` and boot under QEMU.
No board is qualified yet; the first targets are STM32F4 (Anvil) and
i.MX6ULL (Bellows).

## First boot

Requirements: Racket, Arm GNU Toolchain (`arm-none-eabi-gcc`), `qemu-system-arm`.

```
racket tools/build.rkt build rtos      # or: build unix
racket tools/build.rkt run   rtos       # or: run   unix
racket tools/build.rkt test            # both tracks, as CI runs it
```

`tools/build.rkt` is the only build entry point. It finds the toolchain on
`PATH` or in the Windows installer locations, compiles, links, runs QEMU and
checks that each track prints what it should.

Then open the manual of the track you want:

| Track | Manual | Read it with |
|---|---|---|
| Anvil | `rtos/docs/manual.scrbl` | `raco scribble --html rtos/docs/manual.scrbl` |
| Bellows | `unix/docs/manual.scrbl` | `raco scribble --html unix/docs/manual.scrbl` |

Both start with the same shared chapter (`docs/common.scrbl`): how to
build, what a kernel is, what an operating system is, and the reading
order of the track.

## Two systems, one HAL

| Track | CPU | QEMU machine | Real board |
|---|---|---|---|
| `rtos` | Cortex-M4 | `netduinoplus2` | STM32F4 |
| `unix` | Cortex-A7 | `virt` (GICv2, generic timer) | i.MX6ULL |

```
hal/             HAL: console, interrupts, time, panic, context switch; MMU and user-mode interfaces
hal/arm-m/       Cortex-M startup, SysTick, PendSV port
hal/arm-a/       Cortex-A startup, exception stubs, GICv2, generic timer, MMU
lib/             freestanding string helpers
tools/           Racket build tool (build, run, test, check, dist)
docs/            shared manual chapter, roadmap, ADRs, HISTORY

rtos/            Anvil
  kernel/          task, scheduler, tick, wait lists, one file per primitive (no CPU code)
  compat/          FreeRTOS layer in FreeRTOS's header layout; AUTOSAR OS layer (one file per concept)
  examples/        one lesson per file; the entry point lives here too
  boards/          STM32F4 board driver and linker scripts
  docs/            the Anvil manual

unix/            Bellows
  kernel/          kernel threads, ELF loader, processes (fork with copy on write, execve, waitpid)
                   with a round-robin scheduler, files (devices, VFS, ROM fs, RAM fs, pipes),
                   mmap, sbrk, select, signal, mkdir
  compat/          POSIX layer (unistd, fcntl, pthread, sys/mman, sys/select, signal, sys/stat)
  examples/        the lesson program, the shell, echo, cat, ls and env
  boards/          virt board driver and linker scripts
  docs/            the Bellows manual
```

Each directory may include only what the layers beneath it provide: a
kernel sees the HAL interface and nothing about a CPU or a board, a board
never reaches into another board, and nothing under `rtos/` includes
anything under `unix/` or the other way round. `racket tools/build.rkt check`
enforces this; `test` runs it before compiling.

## Taking one system into a project

A product that runs Anvil does not need Bellows, and a project that
runs Bellows does not need the RTOS. `dist` packs one track with exactly
what it depends on and nothing of the other:

```
racket tools/build.rkt dist rtos --version 0.1.0
# -> build/dist/anvil-0.1.0.zip
racket tools/build.rkt dist unix --version 0.1.0
# -> build/dist/bellows-0.1.0.zip
```

Each archive holds one directory (`anvil-0.1.0/` or `bellows-0.1.0/`)
with the track (`rtos/` or `unix/`), `hal/`, `lib/`, `tools/`, the shared
manual chapters, `LICENSE` and a `MANIFEST.sha1` of every file. Only files
tracked by git are packed, so build output never ships, and the same
commit always produces the same bytes. Drop that directory into a project
and `racket tools/build.rkt build <track>` works there unchanged.

## Scope and limits

| Area | Current evidence | Boundary |
|---|---|---|
| rtos boot | QEMU netduinoplus2, USART1 console | Clock tree (PLL) not configured; HSI only |
| rtos scheduler | Fixed priorities, round-robin slices, `k_sleep`, PendSV with FPU frame | — |
| rtos power | Tickless idle: SysTick one-shot until the next deadline, ticks counted on wake, board sleep/wake hooks | No stop mode or RTC wake-up before H1 |
| rtos sync | Semaphores, priority-inheriting mutexes, queues, event groups, memory pools, tick timeouts, ISR-safe gives, interrupt registration | — |
| rtos timers | One-shot and periodic software timers, deadlines honoured by the tickless idle, callbacks run in order by the kernel timer task | No FreeRTOS timer API (`xTimerCreate`) |
| rtos compat | `rtos/compat/freertos`: tasks, queues, semaphores, mutexes, event groups, static allocation only | No software timers, no stream buffers, no recursive mutex (by design) |
| rtos compat | `rtos/compat/autosar`: declared tasks, events, resources, alarms, spinlocks, interrupt control, hooks, X-macro configuration | No schedule tables, no multiple activations, no per-switch hooks |
| unix boot | QEMU virt, PL011 console, generic counter as time base | Programs run as processes (M6), not linked into the image |
| unix interrupts | GICv2 distributor and CPU interface, generic timer tick, software-generated interrupts, handler registration | Handlers do not nest; no threads to wake yet |
| unix power | Tickless idle: generic-timer one-shot until the earliest wake, ticks counted from the counter on wake, the latched one-shot interrupt acknowledged without a tick | Sleep instruction only; no wait-for-event or clock gating before H1 |
| unix memory | Kernel in the high half (TTBR1), bootstrap table in `startup.S`, 1 MB sections, RAM and device attributes, aborts report the fault address (ADR 0004); user tables map 4 KB pages through level-2 tables from a HAL pool (`HAL_MMU_L2_TABLES`) | No huge pages, no ASIDs (a switch is a TLB flush) |
| unix user mode | A program in the low half with its own TTBR0 table and unprivileged CPU mode, `svc` system calls in and out, a user fault stops the program and the kernel continues | No copy-on-write (M8) |
| unix ELF | Programs are ELF files built apart from the kernel (`unix/boards/virt/user.ld`); `k_elf_load` parses, the kernel maps the segment page by page (`k_page`) and copies | No dynamic linking |
| unix processes | Up to eight processes with an address space each, fork (copy on write: shared pages read-only, the first write copies one 4 KB page), wait, exit, zombies reaped by the parent, `waitpid` for any child, exec from a file with an argument vector and an environment (`execve`, `environ`, `getenv`) on any file system (a ROM image in place, or a RAM or disk file read through its vnode), sleep for a number of ticks, `mmap` of zeroed pages or of a file (private: writes stay in the process; shared: written back at `munmap` and exit), `munmap`, `sbrk` (pages on demand), threads as processes sharing one address space (`k_space`), pipes as file vnodes (`k_pipe`: a read on an empty one blocks until a write or the last write end closes, which is the end of the file; a write to one nobody reads is refused), dup, dup2, `select` over a set of descriptors, a shell (`/bin/sh` runs `/bin/echo`, `/bin/cat` (descriptor 0, or each name on its command line), `/bin/env` and `/bin/uptime` (the time since boot): quotes, `<`, `>`, `>>` (append), `|` between up to three programs, `&`, `*` and `?` in a word (the names of the directory that fit), built-in `exit`, `cd`, `mkdir`, `rmdir`, `mv`, `ln`, `ln -s`, `mount`, `umount`, `sleep`, `NAME=value` (with or without `export`) and `$NAME`, a program without a `/` looked up in every directory of `PATH`; `waitpid` with `WNOHANG` collects background jobs), `stat` (kind and size), `opendir`/`readdir`/`closedir`, `/bin/ls`, `malloc`/`free`/`calloc`/`realloc` over `sbrk`, `lseek` on an open file or disk (`SEEK_SET`, `SEEK_CUR`, `SEEK_END`); a count of tables per page (`k_page.c`); the page cache (`k_cache.c`: a file's page is read in once and kept, reads through a descriptor, the loader and a mapping take the same page, writes go through the file and into the page, a page nobody maps is pushed out when the cache is full) | No priorities, no write-back cache, no read-ahead, no `MAP_FIXED`, no priority inheritance, no timed lock, the shell has no variables beyond the environment (no `unset`, a name set before a program is the shell's, no `$?`), globs have no `[...]`, `**` or sorting, the shell reports no end of a background job, `ls` has no long form, free blocks are not merged |
| unix posix | `unix/compat/posix`: `unistd.h`, `fcntl.h`, `pthread.h`, `errno.h`, `sys/mman.h`, `sys/select.h`, `signal.h`, `sys/stat.h`, `stdio.h`: static inline calls on the system calls (open, read, write, lseek, close, dup, dup2, pipe, ftruncate, truncate, fsync, fork, waitpid, getpid, execv, execve, getenv, sbrk, sleep, mmap, munmap, select, select_timeout, pthread_create/join/exit/self/detach, pthread_mutex_lock/unlock, pthread_cond_wait/signal/broadcast, futex_wait/wake, sched_yield, signal, raise, kill, alarm, sigprocmask, mkdir, chdir, unlink, rmdir, link, rename, `opendir`/`readdir`/`closedir`, `stat`, `malloc`/`free`/`calloc`/`realloc`); `errno` is a word of the thread's own block (a page per thread, r9 points at it), set by the kernel when a call fails, with `strerror` and `perror` | No `__thread` variables, no detach as a thread attribute, no `select` timeout finer than a tick (100 ms), no `sigaction` structure, no `st_ino`, owner, times or permissions |
| unix signals | Ten signals with their POSIX numbers (`K_SIG_*`), a pending word and a blocked word per process, delivery at the switch into a process or at the return from a system call (`signal_take`), a handler entered with the signal in `r0` and a user trampoline (`K_SYS_SIGRETURN`) that restores the saved registers, default or ignore dispositions, `kill` of one process or of every other one, `sigprocmask`, `alarm` in seconds delivered from the tick or the tickless wake, a `SIGKILL` ends a blocked process at once, a write to a pipe nobody reads sends `SIGPIPE`, handlers inherited across fork and reset by exec | Handlers do not nest (all other signals blocked while one runs), no `EINTR` (a blocking call is not interrupted by a signal with a handler), orphans of a killed parent stay zombies |
| unix scheduling | Round-robin loop over the RUNNING processes (`k_proc_run`), a process yields or blocks in wait for a child that still runs (`K_SYS_YIELD`, `K_SYS_WAIT`, state BLOCKED), the tick interrupt preempts a process after two ticks (`hal_user_preempt`), tick count as a system call (`K_SYS_TICKS`) | No priorities, no sleep, no timers that wake a process (M8) |
| unix files | Character devices (`k_dev`, the console as `/dev/console`), paths resolved one component at a time by the file system that owns them (`k_vfs`), directories listed by a read (`k_vfs_readdir`), open file descriptions shared by descriptors across fork (`k_file`), a ROM file system at `/bin` with directories as records of records that the build tool packs and `exec` loads from, a writable RAM file system at `/tmp` with directories a program makes (`k_ramfs`, files as pages, `K_OPEN_CREAT`, `mkdir`, `unlink`, `rmdir`), paths relative to a per-process working directory with `.` and `..` resolved by the kernel (`k_vfs_normalize`, `chdir`), block devices as files under `/dev` that move one 512-byte sector at a time (`k_blk`: `/dev/vblk`, the QEMU disk over a virtio-blk driver on the modern virtio-mmio transport, `unix/kernel/k_virtio_blk.c`), a disk file system at `/disk` whose files outlive the board (`k_diskfs`: a superblock, a block bitmap and an inode table, five direct blocks and one indirect block per file, directories of fixed-size entries, hard links (an inode's count of names, the blocks given back at the last one), `rename` within one file system, symbolic links as type-3 inodes whose first block holds the target, followed by the kernel on the last component of a path (`k_vfs_lookup`, a relative target read from the link's directory, ELOOP past the depth limit; `symlink`, `readlink`, `lstat`), made by the build tool's `mkfs` in the same format, no cache and no journal) | No "." and ".." entries stored in a directory, no symbolic links in the RAM file system and none followed in the middle of a path, no rename across file systems, no cache and no journal in the disk file system, one disk request at a time by polling, no sector cache, a file is at most 68096 bytes |
| unix threads | Cooperative round-robin kernel threads over a static array, caller-provided stacks, stack swap in assembly (`hal_ctx_switch`) | No pre-emption (timer-driven yield next) |
| Build | `tools/build.rkt build/run/test` on Windows | CI runs the same test on Linux |
| Hardware | None | Bring-up planned for STM32F4 and i.MX6ULL |

## Direction

The kernels carry no legacy: modern C, static allocation only, no CPU code
outside `hal/` and the board directories, no make or shell scripts.
Historical API shapes live only in the compatibility layers, each with a
note on why it looks that way. See [roadmap](docs/ROADMAP.md), [design
decisions](docs/adr/0001-two-kernel-profiles.md) and [what was left
out](docs/HISTORY.md).

[Kiln](https://github.com/turlamai-labs/kiln), the Racket-to-Cortex-M4
compiler, is a separate project; a later milestone may let it target Anvil
RTOS.

## Contribute

Use [Issues](https://github.com/turlamai-labs/anvil/issues) and see
[CONTRIBUTING](CONTRIBUTING.md) and [SECURITY](SECURITY.md).

[MIT](LICENSE).
