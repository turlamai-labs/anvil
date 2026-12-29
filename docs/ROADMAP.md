# Roadmap

Each milestone ends with a working image under QEMU, a smoke test in
`tools/build.rkt test`, and a chapter draft in `docs/`. Hardware bring-up
milestones additionally require a run on the real board.

## Anvil (`rtos/`, Cortex-M4, STM32F4)

| Milestone | Scope | Status |
|---|---|---|
| M1 | Boot, HAL, SysTick, static task pool, fixed-priority pre-emptive scheduler with round-robin time slicing, PendSV context switch with FPU save | done |
| M2 | Counting semaphores, mutexes with priority inheritance, queues, event groups, fixed-size memory pools, interrupt registration and ISR-safe gives | done |
| M3 | `rtos/compat/freertos`: FreeRTOS-compatible API layer; guide chapter mapping every API to its FreeRTOS counterpart | done |
| M4 | `rtos/compat/autosar`: AUTOSAR OS (ISO 17356-3) API layer: tasks, events, resources, alarms, spinlocks, interrupt control, hooks; X-macro configuration; guide chapter with mapping table and list of what is left out | done |
| M5 | Power: tickless idle (SysTick one-shot, ticks counted on wake), board sleep/wake hooks (`hal/power.c`), wake hook for timers outside the task table (AUTOSAR alarms) | done |
| M6 | Software timers (`rtos/kernel/k_timer.c`): one-shot and periodic, deadlines that the tickless idle honours, callbacks run by one kernel task | done |
| H1 | Hardware bring-up on STM32F4: clock tree (PLL), USART, SysTick timing measured against a logic analyzer or the system timer, low-power timer driver (stop mode, RTC wake-up) | next |

## Bellows (`unix/`, Cortex-A7, i.MX6ULL)

| Milestone | Scope | Status |
|---|---|---|
| M1 | Boot on Cortex-A7, per-mode stacks, VBAR vectors, exception stubs, PL011 console, system timer | done |
| M2 | GICv2 driver, generic timer IRQ, IRQ registration API; QEMU machine moved to `virt` | done |
| M3 | Short-descriptor L1 page table (1 MB sections, identity), RAM/device attributes, MMU and caches on from the board, aborts report FAR/FSR (ADR 0004) | done |
| M4 | Kernel in the high half (TTBR1, bootstrap table in `startup.S`), user mode with a per-program TTBR0 table, system call entry/exit, user faults stop the program instead of the kernel | done |
| M5 | Kernel threads: cooperative round-robin scheduler over a static array (`unix/kernel/k_thread.c`), stack swap in assembly (`hal_ctx_switch`), user programs run from a thread | done |
| M6 | Processes: ELF loader (`unix/kernel/k_elf.c`, programs built as files with `unix/boards/virt/user.ld`), per-process TTBR0 tables, fork/exit/wait (`unix/kernel/k_proc.c`), user context save/load in the HAL | done |
| M7 | Files: character devices (`unix/kernel/k_dev.c`, console driver), VFS lookup through a mount table (`k_vfs.c`), open file descriptions and per-process descriptors (`k_file.c`), a ROM file system built by the build tool (`k_romfs.c`), exec with a section bitmap (`k_proc.c`) | done |
| M8 | (1) Scheduling: round-robin scheduler loop (`k_proc_run`), blocking `wait`, `yield`, tick preemption through `hal_user_preempt` with `K_PROC_QUOTA_TICKS`, `K_SYS_TICKS`. (2) Directories: paths resolved per component by the file system (`k_vfs_lookup`), directory vnodes listed by `k_vfs_readdir`, ROM fs directories as records of records. (3) Copy-on-write fork: shared pages read-only in both tables, a count of tables per page (`k_page.c`), the write fault copies one page (`hal_user_fault`). (4) A writable RAM file system at `/tmp` (`k_ramfs.c`): files as arrays of pages, vnodes read and write through functions, `K_OPEN_CREAT`. (5) `unix/compat/posix`: pthread subset, mmap, dup, pipes, sleep. (6) Second-level pages (4 KB): user tables map small pages through level-2 tables from a HAL pool, the page allocator `k_page.c`, page-granular copy on write; guide chapter mapping each to Linux | (1) (2) (3) (4) (5) (6) done |
| M9 | (1) Waiting for another process: blocking pipes with end-of-file and broken pipes (`k_pipe.c`), a woken call restarted rather than resumed (`k_proc_block`/`k_proc_wake`, `hal_user_ctx_restart`), copy on write for the kernel's own writes into user memory (`k_proc_user_writable`). (2) A shell: `execve` with an argument vector (`k_proc_execve`), `waitpid` for any child (`K_PID_ANY`, the code written by the restarted caller), `dup2`, `/bin/sh` and `/bin/echo`. (3) `sbrk` (`k_proc_sbrk`, pages on demand). (4) `select` over the vnode `ready` and `wait` hooks (`k_file_select`, `unix/compat/posix/sys/select.h`) | done |
| M10 | Tickless idle: `hal_tick_sleep`/`hal_tick_wake` on the generic timer (one-shot in `hal/arm-a/gtimer.c`, the 32-bit value limit, the edge-triggered line and the latched interrupt acknowledged by the handler), the idle loop of `k_proc_run` sleeps until the earliest `wake_tick`, `k_proc_idle_stats`; guide chapter | done |
| M11 | Signals and alarms: pending and blocked words per process with the POSIX numbers (`K_SIG_*`), delivery at the switch into a process or at the return from a system call (`signal_take`, the `k_proc_syscall` wrapper), handlers entered through a user trampoline (`K_SYS_SIGACTION`, `K_SYS_SIGRETURN`) with the frame kept in the kernel, `K_SYS_KILL`, `K_SYS_SIGPROCMASK`, `K_SYS_ALARM` delivered from the tick or the tickless wake, `SIGPIPE` from a pipe with no reader, `unix/compat/posix/signal.h`; guide chapter | done |
| M12 | Directories one can make: paths cleaned by the kernel (`k_vfs_normalize`: absolute under the process's working directory, `.` and `..` resolved by name, correct with no symlinks and no mounts below the first component), a root vnode listing the mount points, the RAM file system as one table of entries with a parent index (`k_ramfs_node`: the root, directories and files), `mkdir`, `unlink` (pages given back), `rmdir` of an empty directory (`k_vfs_mkdir`/`k_vfs_remove`, the file layer refusing an open file), the working directory per process (`cwd`, inherited over fork, kept over exec; `K_SYS_CHDIR`), `K_SYS_MKDIR`/`K_SYS_UNLINK`/`K_SYS_RMDIR`, `sys/stat.h`; guide chapter | done |
| M13 | A shell with pipes, redirection, `cd` and background jobs: words and operators (`sh.c` `next_token`: quotes keep blanks, a backslash takes the next character; `parse` makes a job of up to three programs with `<`, `>`, `|`, `&`), one child per program with a pipe between neighbours and files `dup2`'d onto 0 and 1, built-in `exit`, `cd`, `mkdir`, `rmdir`, `waitpid` with `WNOHANG` (`-1` when there is no child), background children collected before each prompt and at exit, `O_TRUNC` through the `truncate` hook of a vnode (`k_vfs.h`, `k_ramfs`), the position of an open file moved by a write, `/bin/cat`; guide chapter | done |
| M14 | `stat` (`K_SYS_STAT`, `k_file_stat`: a lookup's kind and a file's size; `sys/stat.h` with the kernel's kinds), `opendir`/`readdir`/`closedir` (`dirent.h`) over the file layer's one name per read, `/bin/ls` (a name per line, `/` after a directory, the size after a file), a heap over `sbrk` (`stdlib.h`: `malloc`, `free`, `calloc`, `realloc`; an 8-byte header per block, a free list, the heap grows by a page when nothing fits); guide chapter | done |
| M15 | A disk: a virtio-blk driver over the modern virtio-mmio transport (`unix/kernel/k_virtio_blk.c`: the board's regions through `hal_board_virtio_mmio` in `hal/bus.c`, feature negotiation, one split queue of 8 descriptors, polling, no interrupt), the block layer (`k_blk.c`: a table of devices that move one 512-byte sector, the vnode of a `K_VNODE_BLK` under `/dev` with partial-sector reads and read-modify-write, a request with interrupts masked), `lseek` (`K_SYS_LSEEK`, `k_file_lseek`; `S_IFBLK`), the disk image of the lesson built by the build tool; guide chapter | done |
| M16 | A file system on the disk (`unix/kernel/k_diskfs.c`, mounted at `/disk`: a superblock, a block bitmap and an inode table of 32 inodes of 32 bytes in the first four blocks, five direct blocks and one indirect block per file, directories of 20-byte entries, lookup/create/mkdir/remove/readdir/read/write/truncate through the block layer, every operation with interrupts masked, no cache and no journal), the build tool's `mkfs` writes the same format (1 MiB image with `/motd` and `/etc/version`) and the test checks the image for what the lesson wrote (`disk-image-has?`); guide chapter | done |
| M17 | A program on the disk: the loader reads an ELF through a vnode (`k_elf_load_file`/`k_elf_check_file`: the headers through a reader, each segment handed its file offset and read into its pages through the vnode), so `exec` and `spawn` load a program from the RAM file system or the disk; the lesson copies `/bin/echo` to `/disk/echo` and runs the copy; guide chapter | done |
| M18 | The environment: `execve` takes an environment as well as an argument vector (`k_proc_execve` with `envp`: strings read out of the old image, written onto the new stack, the array's address in r2; `K_PROC_ENV_MAX`), `environ` and `getenv` (`unistd.h`), the shell keeps a table of names (`NAME=value`, `export`, `$NAME`, a program without a `/` looked up in every directory of `PATH`), `/bin/env`; the lesson sets two names and execs `env`; guide chapter | done |
| M19 | Names of a file: `link` (`K_SYS_LINK`, `k_vfs_link`, the disk file system's second entry for an inode and its count of links; the file is gone at the last name) and `rename` (`K_SYS_RENAME`, `k_vfs_rename`: what the new name named is removed first, both paths in one mount; the disk file system and the RAM file system, where an entry keeps its pages and changes parent), a descriptor open across a rename, the order of writes that keeps a file reachable; `stdio.h` with `rename`, `unistd.h` `link`, the shell's `mv` and `ln`; the lesson checks each and the refusals; guide chapter | done |
| M20 | A file in memory: `mmap` of a descriptor (`K_SYS_MMAPFILE`: a record of the space holds a copy of the vnode, the range, the offset and shared or private; the pages are read through the vnode at the first touch, `hal_user_fault` then `fmap_fill`), private mappings as read-only pages under copy on write, shared mappings written back page by page at `munmap` (`K_SYS_MUNMAP`) and when the space is released; fork copies the space's break, next mapping and records; `sys/mman.h` in the POSIX form with `MAP_SHARED`, `MAP_PRIVATE`, `MAP_FAILED` and `munmap`; the lesson checks each and the refusals; guide chapter | done |
| H1 | Hardware bring-up on i.MX6ULL: U-Boot `bootz`, i.MX UART driver, GIC, generic timer, SDRAM already configured by U-Boot | planned |

## Shared

| Item | Status |
|---|---|
| `tools/build.rkt`: build, run, test, clean | done |
| `tools/build.rkt check`: include layering and no-asm rules, run by `test` | done |
| GitHub Actions CI (build + QEMU smoke test on Linux) | done |
| Scribble manual skeleton (guide + reference) | done |
| Guide chapters per milestone | Anvil M1 to M6 done; Bellows M1 to M20 done |
| Tree laid out by track (`rtos/`, `unix/`); the layering check forbids includes across tracks (ADR 0005) | done |
| Two manuals, Anvil and Bellows, sharing one opening chapter on kernel versus operating system | done |
| `tools/build.rkt dist <track> --version X`: a source bundle per track (the track, hal, lib, tools, shared manual chapters, LICENSE, MANIFEST.sha1) named after the product | done |
| Per-track source bundles published with a release | planned |
