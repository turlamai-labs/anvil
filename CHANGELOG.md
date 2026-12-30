# Changelog

All notable changes to Anvil are recorded here. The format is based on
[Keep a Changelog](https://keepachangelog.com/).

## [Unreleased]

### Added

- Bellows milestone 31: the tools over the calls. The shell has `ln -s`,
  `mount`, `umount` and `sleep` in seconds; `ls` lists an entry that is
  not a directory as itself, with an arrow and the target after a link;
  `/bin/uptime` writes the time since boot. The thirty-first lesson;
  guide chapter.
- Bellows milestone 30: mounting at run time. `mount(source, target)`
  (`K_SYS_MOUNT`) gives the file system at one mount point a second one
  (a copy of the table entry; the mount table has two free slots), and
  `umount(target)` (`K_SYS_UMOUNT`) takes the name away, refused with
  EBUSY while a descriptor is open on a file the mount answered.
  `sys/mount.h` joins the POSIX layer. The thirtieth lesson; guide
  chapter.
- Bellows milestone 29: the clock and sleeping. `gettimeofday`,
  `clock_gettime` (`CLOCK_REALTIME` and `CLOCK_MONOTONIC` answer the
  same clock, `hal_millis` since boot: the board has no time of day)
  and `nanosleep`, which keeps its request and reads the clock at
  every tick, so a sleep is at least the request and at most a tick
  more; `sleep` goes through it. `time.h` and `sys/time.h` join the
  POSIX layer. The twenty-ninth lesson; guide chapter.
- Bellows milestone 28: symbolic links. The disk file system keeps a
  link as an inode of type 3 whose first block holds the target
  (`diskfs_symlink`); the VFS follows a link that is the last component
  of a path, the target relative to the link's directory unless it
  starts with `/`, at most `K_VFS_LINK_DEPTH` times (ELOOP).
  `symlink`, `readlink` and `lstat` (`K_SYS_SYMLINK`, `K_SYS_READLINK`,
  `K_SYS_LSTAT`); `unlink` removes the link and not what it names. The
  twenty-eighth lesson; guide chapter.
- Bellows milestone 27: appending and names that fit. `O_APPEND`
  (`K_OPEN_APPEND`): every write of the description goes to the end the
  file system holds then. The shell has `>>`, `*` and `?` in a word
  (the names of the directory that fit, in its order), and `cat`
  copies each name on its command line. The twenty-seventh lesson;
  guide chapter.
- Bellows milestone 26: a detached thread. `pthread_detach`
  (`K_SYS_DETACH`) marks a thread of the caller's space (the thread
  itself may call it, with `pthread_self`); it is reaped as it ends,
  its pages go back then, and `pthread_join` answers -1 with ECHILD.
  A wait by id on a free slot answers ECHILD instead of blocking.
  The twenty-sixth lesson; guide chapter.
- Bellows milestone 25: a time limit on waiting. `select_timeout`
  (`sys/select.h`) is `select` with a limit in ticks of the kernel; the
  call blocks with `k_proc_block_until`, which keeps the tick the
  tickless idle starts the tick for, and when the tick comes first the
  call is made again with a flag (`k_proc_timed_out`) and answers 0
  with both sets empty unless something is ready by then. The
  twenty-fifth lesson; guide chapter.
- Bellows milestone 24: a file's size. `ftruncate` (`K_SYS_FTRUNCATE`)
  and `truncate` (`K_SYS_TRUNCATE`) make a file a given number of bytes
  long: the vnode's truncate takes the size, the file system frees the
  blocks past it and zeroes the tail of the last block, every open
  description learns the new size and the file's pages leave the cache.
  `fsync` (`K_SYS_FSYNC`) answers 0: every write reached the disk as it
  was made. The twenty-fourth lesson; guide chapter.

- Bellows milestone 23: errno and the thread's own block. A kernel
  function that is about to answer -1 says why in `k_errno`
  (`unix/kernel/k_errno.h`); the call copies it into the calling
  thread's block when it returns -1 and leaves the thread's errno alone
  otherwise. Every thread has a block of its own (a page the kernel
  maps under the stack; r9 points at it, reserved with `-ffixed-r9`), so
  errno is per thread. `errno.h`: `errno` as the word r9 points at,
  `__errno_location`, `strerror`, `perror`. The twenty-third lesson;
  guide chapter.

- Bellows milestone 22: the page cache (`k_cache.c`). A file's page is
  read in once and kept (thirty-two pages, named by the vnode's read
  function and the file system's handle); reads through a descriptor,
  the program loader and a mapping's page fault take the same page, so a
  descriptor's write is what a mapping reads. Writes go through the
  file first and into the cached page; when the cache is full a page
  nobody maps is pushed out; a file made empty or removed drops its
  pages. The twenty-second lesson; guide chapter.

- Bellows milestone 21: the futex. `K_SYS_FUTEX_WAIT` compares a word
  of the program's memory with a value and sleeps the caller unless
  they differ; `K_SYS_FUTEX_WAKE` wakes up to n waiters on that address
  in the caller's address space. Mutexes and condition variables are
  built in `pthread.h` over it (`pthread_mutex_lock` and friends,
  `pthread_cond_wait`, `pthread_cond_signal`, `pthread_cond_broadcast`,
  `futex_wait`, `futex_wake`); `sched.h` has `sched_yield`. The
  twenty-first lesson; guide chapter.

- Bellows milestone 20: a file in memory. `mmap` of a descriptor
  (`K_SYS_MMAPFILE`) keeps a record of the mapping in the address
  space (a copy of the vnode, the range, the offset, shared or private;
  four per space) and maps nothing until the page is touched: the fault
  handler reads the page through the vnode and maps it. A private
  mapping is read-only and copies on write; a shared mapping is written
  back to the file page by page at `munmap` (`K_SYS_MUNMAP`) and when
  the space is released, within what the file had when it was mapped.
  `sys/mman.h` takes the POSIX form (`MAP_SHARED`, `MAP_PRIVATE`,
  `MAP_ANONYMOUS`, `MAP_FAILED`, `munmap`). fork copies the space's
  break, next mapping address and mapping records. The twentieth
  lesson; guide chapter.

- `tools/build.rkt test` matches the expected lines in order: a
  lesson's report that repeats an earlier lesson's value no longer
  passes for it. The nineteenth lesson's two checks that read through a
  descriptor opened before a removal or a rename (both refused by the
  kernel) open it after; the lesson reports 1023 as its text says.

- Bellows milestone 19: names of a file. `link` makes a second
  directory entry for an inode of the disk file system and counts it;
  the file's blocks go back when the last name does. `rename` moves an
  entry (what the new name named is removed first; a directory cannot
  go into itself; both paths must be in one file system) in the disk
  file system and the RAM file system, where an entry keeps its pages.
  A descriptor open across a rename reads on: it holds the file, not
  the name. `K_SYS_LINK`, `K_SYS_RENAME`, `k_vfs_link`, `k_vfs_rename`;
  `unistd.h` `link`, `stdio.h` `rename`; the shell's `mv` and `ln`. The
  nineteenth lesson; guide chapter.

- Bellows milestone 18: the environment. `execve` takes an environment
  as well as an argument vector (`k_proc_execve` reads both out of the old
  image and writes them onto the new stack; the program starts with the
  environment's array in r2); `unistd.h` has `environ`, `getenv` and
  `execve`, and `execv` passes the program's own environment. The shell
  keeps a table of names (`NAME=value`, with or without `export`), expands
  `$NAME` before cutting a line, and looks a program without a `/` up in
  every directory of `PATH` (`/bin:/disk` when not set). `/bin/env` writes
  what it was given. The eighteenth lesson; guide chapter.

- Bellows milestone 17: a program on the disk. The ELF loader reads a
  program through a vnode (`k_elf_load_file`, `k_elf_check_file`: the
  headers through a reader into one page, every segment handed its place
  in the file and read into its pages through the vnode), so `exec`,
  `execve` and the kernel's spawn load a program from the RAM file system
  or the disk as well as from the ROM image. The lesson copies `/bin/echo`
  to `/disk/echo` and runs the copy; the test finds it in the image.
  The disk file system keeps a small pool of names for its vnodes, so a
  process is named after the file it exec'd. The seventeenth lesson;
  guide chapter.

- Bellows milestone 16: a file system on the disk (`unix/kernel/k_diskfs.c`,
  mounted at `/disk`). The format: a superblock, a block bitmap and an
  inode table of 32 inodes of 32 bytes in the first four blocks, five
  direct blocks and one indirect block per file (68096 bytes at most),
  directories of 20-byte entries. The file system answers the VFS with
  lookup, create, mkdir, remove, readdir, read, write and truncate through
  the block layer, with no cache and no journal, every operation with
  interrupts masked. The build tool's `mkfs` writes the same format (a
  1 MiB image with `/motd` and `/etc/version`, written through to the host
  file under QEMU) and the test checks the image for the entries the
  lesson made. The sixteenth lesson; guide chapter.

- Bellows milestone 15: a disk. A virtio-blk driver over the modern
  virtio-mmio transport (`unix/kernel/k_virtio_blk.c`: the board's regions
  through `hal_board_virtio_mmio` (`hal/bus.c`), feature negotiation, one
  split queue of 8 descriptors, completion by polling); the block layer
  (`unix/kernel/k_blk.c`: a table of devices that move one 512-byte
  sector, the block device as a `K_VNODE_BLK` file under `/dev` whose
  partial-sector writes change those bytes alone, a request with
  interrupts masked); `lseek` (`K_SYS_LSEEK`, `SEEK_SET`/`SEEK_CUR`/
  `SEEK_END`) and `S_IFBLK`; the build tool writes the lesson's
  disk image and gives it to QEMU as a virtio-blk device (modern
  transports: `-global virtio-mmio.force-legacy=false`). The fifteenth
  lesson; guide chapter.

- Bellows milestone 14: `ls`, `stat` and a heap. `stat` (`K_SYS_STAT`)
  answers a lookup's kind (a device, a file or a directory; the kernel's
  numbers in `sys/stat.h`) and a file's size; `opendir`, `readdir` and
  `closedir` (`dirent.h`) list a directory through the file layer's one
  name per read; `/bin/ls` lists a directory with `/` after a directory
  and the size after a file; `malloc`, `free`, `calloc` and `realloc`
  (`stdlib.h`) keep a free list of 8-byte-header blocks over `sbrk` and
  grow the heap by a page only when nothing fits. The fourteenth
  lesson; guide chapter.

- Bellows milestone 13: a shell with pipes, redirection, `cd` and
  background jobs. `sh` cuts a line into words and operators (quotes
  keep blanks, a backslash takes the next character), runs a job of up
  to three programs with a pipe between neighbours, `<` and `>` on
  each program (a file is `dup2`'d onto descriptor 0 or 1) and `&` to
  run the job in the background; `exit`, `cd`, `mkdir` and `rmdir` are
  built in. `waitpid` takes `WNOHANG` as a third argument (0 when no
  child has ended, -1 when there is none) and no longer blocks forever
  when asked for any child and there is none; `O_TRUNC` and the
  `truncate` hook of a vnode (`k_vfs.h`, the RAM file system gives its
  pages back); `cat` under `/bin`. A write to a file moves the
  description's position (a second write went over the first). The
  thirteenth lesson; guide chapter.

- Bellows milestone 12: directories one can make. The RAM file system is
  one table of entries with a parent index, so a program can `mkdir`,
  create files in the directory and `rmdir` it when it is empty;
  `unlink` removes a file and gives its pages back (the file layer
  refuses a file a descriptor still holds). Paths are cleaned by the
  kernel (`k_vfs_normalize`): a relative path is put under the
  process's working directory, `.` and `..` are resolved by name; each
  process has a working directory (`chdir`, inherited over fork, kept
  over exec); `/` is a directory listing the mount points. `mkdir` in
  `sys/stat.h`, `chdir`, `unlink`, `rmdir` in `unistd.h`; `strcpy`,
  `strcat` and `memcmp` in `lib/string`; the twelfth lesson; guide
  chapter.

- Bellows milestone 11: signals and alarms. Each process has a pending
  and a blocked word; a signal is taken when the kernel switches into
  the process or when its system call returns, never from an interrupt.
  Handlers run with every other signal blocked, are entered with the
  signal number in `r0` and return through a user trampoline
  (`K_SYS_SIGRETURN`); the interrupted registers stay in the kernel's
  record, nothing is pushed on the user stack. `kill` (one process or
  every other one), `sigprocmask`, `alarm` in seconds delivered from
  the tick or the tickless wake, `SIGPIPE` to a program writing a pipe
  nobody reads, handlers inherited across fork and reset by exec; the
  POSIX names in `unix/compat/posix/signal.h`; the eleventh lesson in
  `user_hello`; guide chapter.

### Changed

- The tree is laid out by track: `rtos/` (Anvil) and `unix/`
  (Bellows, the new name of the Unix-style kernel) each hold their
  kernel, compatibility layers, examples, board files and manual;
  `hal/`, `lib/`, `tools/` and `docs/` are shared. The layering check
  forbids an include from one track into the other. The single manual
  became two, `rtos/docs/manual.scrbl` and `unix/docs/manual.scrbl`,
  which share one opening chapter (`docs/common.scrbl`) on what a kernel
  and an operating system are and on the reading order of each track
  (ADR 0005).

### Added

- Bellows tickless idle: when every process sleeps until a tick, the
  idle loop of `k_proc_run` masks interrupts, stops the 10 Hz tick and
  loads the ARM generic timer once for the ticks until the earliest
  `wake_tick` (`hal_tick_sleep`); on wake the counter says how many ticks
  passed (`hal_tick_wake`) and the sleepers are woken. The timer line is
  made edge-triggered (`hal_gic_set_edge`) so the one-shot's interrupt is
  latched while masked, and the timer handler acknowledges it without a
  tick (`arm_a_timer_take_oneshot`). `k_proc_idle_stats` reports the
  sleeps and the ticks passed with the tick stopped; the lesson's last
  line shows two sleeps of ten ticks each with no tick interrupt.
  Manual chapter "Bellows: sleeping without a tick".
- Anvil software timers (`rtos/kernel/k_timer.c`): `k_timer_init`,
  `k_timer_start` (one-shot or periodic, safe from interrupt handlers),
  `k_timer_stop`, `k_timer_running`. Running timers are deadlines the
  tickless idle honours; expired ones are handed to a kernel "timer"
  task (priority `K_TIMER_PRIO`, just above idle) that runs their
  callbacks in order of expiry, so a callback may block or stop a timer.
  The task pool grew to 32 entries for the timer task. Lesson 8
  (`rtos/examples/demo_timer.c`) runs a one-shot and a periodic timer
  that stops itself; the manual has the chapter "RTOS: software
  timers".
- Anvil tickless idle: when nothing is ready, the idle task stops the
  1 kHz tick, loads SysTick once for the time until the next deadline
  and sleeps; on wake the HAL counts the ticks that passed and keeps the
  fraction of a tick, so `k_ticks` and `hal_millis` do not drift. Board
  sleep/wake hooks (`hal_board_sleep`, `hal_board_wake`, weak defaults in
  `hal/power.c`) let a board enter a deeper sleep state. `k_sched_next_wake`
  collects the deadlines of sleeping and timed-waiting tasks and of a
  wake hook; the AUTOSAR layer registers `os_alarm_next` so alarms are
  not slept through. `k_idle_stats` reports the stops and the ticks
  spent with the tick stopped. Lesson 7 (`rtos/examples/demo_tickless.c`)
  measures a 300-tick sleep and a 200-tick timed wait; the manual has the
  chapter "RTOS: sleeping without a tick".
- `racket tools/build.rkt dist <track> --version X` packs one track into
  a source bundle (`anvil-X.zip` or `bellows-X.zip`) with the HAL,
  the library, the build tool, the shared manual chapters, `LICENSE` and
  a `MANIFEST.sha1`; only git-tracked files go in, so a project that
  uses one system never receives the other.
- Unix: a shell, a heap and select (Milestone 9 (2) to (4)). `execve`
  (k_proc_execve) passes an argument vector to the new program, copied
  across the table change and written onto the new stack; `waitpid`
  with K_PID_ANY waits for any child and writes the code through the
  woken caller's own tables (the call is restarted, as a pipe wake
  does); `dup2` (k_file_dup2) makes one descriptor a second name for
  another; `sbrk` (k_proc_sbrk) maps or unmaps pages at the end of the
  data; `select` (k_file_select, unix/compat/posix/sys/select.h) waits on a
  set of descriptors through the vnode's `ready` and `wait` hooks,
  which replace the `block` hook. New programs unix/examples/sh.c
  (reads commands from its standard input, runs them under /bin) and
  unix/examples/echo.c. Descriptors per process 8, open descriptions
  16. The lesson's ninth and tenth runs exercise them. Manual chapter
  "Unix: a shell, a heap, and select".
- Unix: blocking pipes (Milestone 9 (1)). A read on an empty pipe blocks
  until a write puts bytes in or the last write end is closed (then it
  returns 0, the end of the file); a write that does not fit blocks until
  a read makes room; a write with no read end open is refused. A process
  blocked in a call is restarted, not resumed: k_proc_block and
  k_proc_wake (unix/kernel/k_proc.c) back the saved pc up to the svc
  instruction (hal_user_ctx_restart) so the call is made again when the
  process runs. Vnodes gained hooks (k_vfs.h: opened, closed, and
  the wait hook that `ready` joined below) and K_VFS_WOULD_BLOCK as
  the answer "not now, later"; vnodes
  are made in one place (k_vnode_init), which zeroes them. The lesson's
  eighth run forks, blocks on the pipe, sees the end of the file and a
  broken pipe. Manual chapter "Unix: waiting for the other side".

### Fixed

- Unix: a pipe read returned the end of the file after one byte: the
  file layer ended a read at the vnode's size, which is zero for a
  pipe. A vnode that is a stream (`stream` in k_vnode) has no position
  and ends when its read function says so.
- Unix: a pipe was never given back (K_PIPE_MAX pipes per run); it is
  free again when no description of either end is left.
- Unix: the first `sbrk` mapped the page the program's `.bss` ends in
  again, zeroing the globals in it; the heap's pages start at the next
  page boundary.
- Unix: the kernel's copy into a program's memory after a read
  (k_user_out) was a write the program's fault handler never saw, so
  after a fork it hit the read-only shared page (a fault) or, had the
  table let the kernel through, would have written into the page the
  other process reads. k_proc_user_writable copies the page first; the
  kernel's write is the program's write.
- Unix: the POSIX layer (unix/compat/posix: unistd.h, fcntl.h, pthread.h,
  sys/mman.h), static inline calls on the system calls: open, read,
  write, close, dup, pipe, fork, waitpid, getpid, sleep, mmap,
  pthread_create, pthread_join, pthread_exit. New in the kernel for
  it: dup (k_file_dup), pipes as file vnodes over a ring of bytes
  (k_pipe.c, not blocking), sleep with a tick to wake on, mmap of
  zeroed pages at the address space's next free address, and
  threads: processes that share one address space (k_space), each
  with its own stack; exec is refused for a thread. The lesson's
  seventh run uses all of them. Manual chapter "Unix: the POSIX
  layer"; Milestone 8 (5) done.
- Unix: a writable RAM file system (unix/kernel/k_ramfs.c, at
  /tmp): flat, eight files of up to eight pages. A file vnode now
  reads and writes through functions (k_vfs_read_fn, k_vfs_write_fn;
  the ROM image reads from its bytes in place and has no write), a
  file system that can create files gives k_vfs_mount a create
  function (k_vfs_create), and k_file_open takes flags:
  K_OPEN_CREAT makes a missing file. A file whose bytes are not in
  place is not a program (exec refuses it). The lesson's sixth run
  writes /tmp/hello, reads it back and is refused on /bin. Manual
  chapter "Unix: a writable file system"; Milestone 8 (4) done.

### Changed

- Unix: second-level pages. A user table maps 4 KB pages: each level-1
  entry points at a level-2 table of 256 small pages (`hal/mmu.c`),
  taken from a pool of `HAL_MMU_L2_TABLES` and given back by
  `hal_mmu_user_table_clear`. `unix/kernel/k_page.c` allocates the
  arena in pages and counts the tables that map each. The ELF loader
  maps a segment page by page, the stack is `K_PROC_STACK_PAGES` pages,
  and copy on write copies one page (`copy on write at 0x20f000` in
  the lesson). `hal_mmu_user_map` and `hal_mmu_user_protect` take page
  aligned ranges; `hal_mmu_user_entry` is replaced by
  `hal_mmu_user_page` (one address) and `hal_mmu_user_next_page` (walk
  a table); `k_proc_section_alloc` and `k_proc_section_free` are
  replaced by `k_page_*`. Manual chapter "Unix: pages and copy on
  write"; Milestone 8 (6) done.
- Unix: copy-on-write fork. fork maps the parent's pages into the
  child at the same physical addresses and marks them read-only in both
  tables (`hal_mmu_user_protect`, AP full with APX); the page allocator
  counts the tables mapping each. A write fault in user mode asks
  the kernel first (`hal_user_fault`): a shared page is copied for
  the writer, and the faulting store is retried; when the writer is the
  last table, the entry is made writable with no copy. Exit and exec
  give pages back through the count. The HAL gains
  `hal_mmu_tlb_flush`. The lesson's fork shows both paths in the
  kernel's lines (`copy on write at ...`). Manual chapter "Unix: copy
  on write"; Milestone 8 (3) done.

### Added

- Unix: directories. A path below the mount point is resolved one
  component at a time by the file system that owns it (`k_vfs_lookup`
  hands it the rest; `.` and `..` are rejected); a directory is a vnode
  kind (`K_VNODE_DIR`) that lists its entries through `k_vfs_readdir`,
  and a read on it returns one name per call and 0 at the end. The ROM
  image has file (`'R'`) and directory (`'D'`) records, a directory's
  data being a record stream of its own; the build tool puts a file
  named `dir/name` into that directory. `/dev` is a directory of the
  device table (`k_dev_name`). `lib/string` gains `strcspn`. The
  lesson's fifth run lists `/bin` and `/dev` and reads `/bin/etc/motd`.
  Manual: "Unix: directories" chapter, reference; Milestone 8 (2) done.

### Changed

- Unix: scheduling. `k_proc_run` is now a round-robin scheduler over the
  RUNNING processes: fork makes the child RUNNING and returns its id to
  the parent at once; `K_SYS_YIELD` (new) gives up the CPU; `K_SYS_WAIT`
  blocks the parent (state BLOCKED) while the child still runs and wakes
  it with the exit code; the tick interrupt calls `k_proc_tick` and, when
  the interrupt hit user mode, `hal_user_preempt` takes the CPU away
  after `K_PROC_QUOTA_TICKS` (2) ticks; `K_SYS_TICKS` (new) returns the
  tick count. `hal_user_enter`/`hal_user_enter_ctx` return
  `HAL_USER_EXITED`/`HAL_USER_FAULTED`/`HAL_USER_SUSPENDED`; the new
  `hal_user_resume` ends a program's turn from a system call or interrupt
  handler; the IRQ entry saves the full frame like SVC. The lesson's fork
  now interleaves (parent, child, parent blocks, child exits, parent
  resumes) and a fourth run spins for ten ticks and is preempted five
  times. Manual: "Unix: scheduling" chapter, scheduling reference,
  Milestone 8 (1) done.

### Added

- Unix: files. `unix/kernel/k_dev.{h,c}` is the character device model
  and `k_console.c` its first driver (the HAL UART as `/dev/console`);
  `k_vfs.{h,c}` resolves paths through a mount table; `k_file.{h,c}`
  holds open file descriptions shared by descriptors across fork;
  `k_romfs.{h,c}` mounts a ROM image the build tool packs from the user
  ELFs at `/bin`; `k_user.{h,c}` copies between user addresses and
  kernel buffers. New system calls open, read, write, close and exec.
  `k_proc_spawn` takes a path; `k_proc_exec` replaces the running
  process after `k_elf_check` validated the new image and keeps its
  open files; sections are tracked in a bitmap and given back on exit
  or exec. User ELFs are linked stripped. Manual: "Unix: files" chapter,
  files reference; Milestone 7 done.
- Unix: processes. `unix/kernel/k_proc.{h,c}` gives a program an address
  space of its own (a level-1 table per process, sections from a fixed
  arena) and the system calls fork, wait and getpid; exit stays the
  HAL's. Fork copies every section of the parent into the child's own,
  copies the saved registers, runs the child at once and resumes the
  parent with the child's id when the child has exited (cooperative and
  nested, no pre-emption). A process that faults is stopped and the
  kernel runs on; a zombie's slot is freed when its parent waits. The
  HAL gains a user context: `hal_user_ctx_save` (from the full SVC
  frame, r0 to r12 and the user sp/lr), `hal_user_ctx_load` and
  `hal_user_enter_ctx`. Manual: "Unix: processes" chapter, HAL and
  process reference; Milestone 6 done.
- Unix: ELF loader. `unix/kernel/k_elf.{h,c}` reads a 32-bit ARM
  executable and hands each loadable segment to a callback; the caller
  maps one 1 MB section per segment from a simple arena, copies the file
  bytes and zeroes `.bss`. User programs are no longer part of the
  kernel image: `tools/build.rkt` compiles each program in a profile's
  `user-programs` on its own, links it with `unix/boards/virt/user.ld` and
  carries the ELF into the kernel as a byte array. `unix/boards/virt/virt.ld`
  loses its user sections. Manual: "Unix: loading an ELF" chapter, ELF
  reference.
- Unix: kernel threads. `unix/kernel/k_thread.{h,c}` is a cooperative
  round-robin scheduler over a static array of up to eight threads with
  caller-provided stacks; `k_thread_start` runs them until every one has
  exited and returns to its caller (thread 0). The Cortex-A swap is
  `hal_ctx_make`/`hal_ctx_switch`/`hal_ctx_start`
  (`hal/arm-a/context.{c,S}`): nine words of frame, the swap itself in
  assembly because the stack changes under the compiler's feet. Lesson 5:
  three threads that yield and a thread that runs the user program.
  Manual: "Unix: kernel threads" chapter, HAL and thread reference.
- Unix: user mode. The kernel is linked in the high half of the address
  space (`KVA_OFFSET`, `unix/boards/virt/virt.ld`) and `hal/arm-a/startup.S`
  bootstraps it: `.text.boot` runs on physical addresses, maps its own
  section under both addresses of the one level-1 table, sets
  `TTBCR.N = 1`, TTBR0 = TTBR1 = table, and turns the MMU and caches on
  before any C runs (`hal_mmu_enable` is gone). `hal/mmu.h` maps return
  the kernel's address; `hal_mmu_user_map/switch/clear` hand the low
  half to a program. `hal_user_enter`/`hal_user_resume` (Cortex-A)
  enter user mode and come back; `hal/user.h` holds the program's side
  of a system call (`svc #0`), `hal_svc_entry` and the kernel's
  `hal_user_syscall_handler` the other. A fault in a program is
  reported and the program is stopped; the kernel continues. Lesson 4:
  `unix/examples/user_hello.c`. Manual: "Unix: user mode" chapter, MMU
  and user-mode reference. ADR 0004 updated to the implemented model.
- Unix: translation. `hal/mmu.h` (the contract: the board lists RAM and
  device ranges, the HAL maps them and returns the kernel's address) and
  `hal/arm-a/mmu.c` (a short-descriptor level-1 table of 1 MB sections,
  RAM write-back and executable, devices uncached and execute-never,
  everything else a fault; TLB and branch predictor flushed). ADR 0004
  records the address space model and what M5 will add.
- Cortex-A: aborts report the fault address (DFAR/IFAR) and the fault
  kind (section/page translation or permission fault, and whether it was
  a write).
- Cortex-A: `startup.S` zeroes `.bss`; RAM is not zero on a real board
  and the page table must start as all faults.
- Unix: lesson 3, the end of `unix/examples/main.c`: a read of an
  unmapped address becomes a data abort with the address in it.
- Manual: a milestone 3 chapter for the unix profile and the MMU
  reference.

- Unix: the Cortex-A interrupt path. `hal/gicv2.h` and
  `hal/arm-a/gicv2.c` bring up a GICv2 (distributor and CPU interface),
  route every line to core 0, keep one handler per INTID and pend
  software-generated interrupts in software; `hal/arm-a/gtimer.c` drives
  the tick from the ARM generic timer; `hal_irq_attach`, `hal_irq_pend`
  and `hal_in_isr` now work on this profile through the same HAL
  contract as on Cortex-M.
- HAL: `hal_board_irq_init`, the board's hook for its interrupt
  controller; `hal_irq_init` calls it on Cortex-A.
- Unix: lesson 2, `unix/examples/main.c`: ticks from the generic timer
  and an SGI pended from thread mode.
- Manual: a milestone 2 chapter for the unix profile (what a GIC is,
  the three files, the HAL contract, what the port leaves out) and the
  reference entries for the new and changed HAL calls.

### Changed

- Unix: the QEMU machine is `virt` (`-cpu cortex-a7`), replacing
  `raspi2b`; `boards/raspi2` is removed and `unix/boards/virt` added (ADR
  0002, amended).

### Fixed

- Cortex-A: the exception vector table was not 32-byte aligned, so VBAR
  ignored its low bits and every exception entered the prefetch-abort
  handler. Milestone 1 never took an exception and did not notice.
- RTOS: `rtos/compat/autosar`, the AUTOSAR OS (ISO 17356-3) API on top of
  the kernel: tasks declared with `OS_TASK_DEF`/`TASK` and activated,
  terminated, chained; events for extended tasks; resources (kernel
  priority inheritance behind the standard's ceiling); counters and
  alarms (single-shot and periodic, expiring from the tick hook);
  spinlocks with the standard's deadlock checks; the three
  interrupt-control pairs; `StartOS`/`ShutdownOS` and the startup,
  shutdown and error hooks. Configuration is an X-macro block written
  the way a generator would emit it. No schedule tables, no multiple
  activations, no per-switch hooks.
- Kernel: `k_sched_set_tick_hook`, the one hook the kernel has; the
  AUTOSAR layer runs its alarms from it.
- Board: `BOARD_BUTTON_IRQ` (EXTI1) for a second ISR in the demos.
- Manual: a milestone 4 chapter with the service-to-primitive mapping
  table, the list of what the port leaves out and why, and the
  reference for every service and configuration macro.
- RTOS: `rtos/compat/freertos`, the FreeRTOS API on top of the kernel:
  `xTaskCreateStatic`, `vTaskDelay`, `vTaskDelete`, nested
  `taskENTER_CRITICAL`, `xQueueCreateStatic`/`xQueueSend`/`xQueueReceive`
  (copying semantics rebuilt from two semaphores and a ring),
  `xSemaphoreCreate{Binary,Counting,Mutex}Static` with `xSemaphoreTake`
  and `xSemaphoreGive`, and the event group calls, each with its
  `FromISR` variant. Only static allocation; no recursive mutex.
- `lib/string.h` declares the freestanding string helpers.
- Manual: a milestone 3 chapter with the FreeRTOS-to-anvil mapping table
  and the reference entries for the compatibility layer.
- RTOS: counting semaphores, non-recursive mutexes with priority inheritance,
  fixed-capacity queues, event groups (all/any waits, clear-on-exit) and
  fixed-size memory pools, every blocking call with a tick timeout.
  Blocking from interrupt context panics; gives, sends, sets and frees are
  safe from ISRs. A double free panics at the call that made it.
- HAL: `hal_in_isr`, `hal_irq_init`, `hal_irq_attach` and `hal_irq_pend`.
  On Cortex-M every external vector entry dispatches through one C handler;
  PendSV and SysTick run at the lowest exception priorities.
- RTOS demo and smoke test cover a semaphore given from a software-pended
  interrupt, priority inheritance observed as the owner's effective
  priority at release, a producer/consumer queue, a timed-out receive, an
  event wait satisfied by two separate sets, and a pool allocation that
  blocks until another task frees a block.
- Manual: guide chapter for milestone 2 and reference entries for the
  synchronisation API.

### Changed

- `K_MAX_TASKS` is 24 (was 16): the FreeRTOS lesson adds five tasks.
- One idea per file: the synchronisation primitives are `k_sem`, `k_mutex`,
  `k_queue`, `k_event` and `k_pool`, each built on the kernel-private wait
  list in `k_wait.c`. The demos moved to `rtos/examples/`, one lesson per
  file, and both profile entry points (`rtos/examples/main.c`,
  `unix/examples/main.c`) live next to them, so `kernel/` knows nothing
  about a board.
- `racket tools/build.rkt check` enforces the layering: a directory may
  include only what the layers beneath it provide, and no inline assembly
  outside `hal/`. `test` runs it before compiling.
- Console output is atomic per line: `k_printf` runs with interrupts masked
  so pre-empted tasks cannot interleave characters.
- `cpsie i` is followed by `isb` so a pending exception is taken before the
  next instruction instead of at a later block boundary.
