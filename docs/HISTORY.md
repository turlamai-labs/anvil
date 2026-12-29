# What we deliberately left out

This project has no historical baggage to carry. Everything below is either a
legacy wart or a design that made sense once and does not anymore. We do not
implement it in the kernels; where it matters for understanding real-world
systems, the guide explains it in a "history" box.

## Language and ABI

- **Pre-C23 C.** K&R function declarations, implicit `int`, `register`,
  trigraphs, old-style casts that silently drop qualifiers. We compile with
  `-std=c2x -Wall -Wextra -Werror`.
- **Compiler extensions as a habit.** `__attribute__((weak))` is the only
  one we rely on, for HAL defaults that a port may override. No builtins for
  bit tricks: the scheduler's priority scan is a plain loop.
- **`long` as "the 32-bit type".** The public API uses `<stdint.h>` types
  and `<inttypes.h>` format macros, so the same code compiles on an ABI where
  `uint32_t` is `unsigned long`.

## Kernel design

- **Heap allocation inside the kernel.** Every task, stack and pool is
  static and caller-owned. `k_task_create` takes a stack, not a size.
- **x86, real mode, 16-bit, 8-bit.** The targets are ARMv7E-M (Cortex-M4)
  and ARMv7-A (Cortex-A7). Other ISAs arrive as new `hal/` ports, not as
  `#ifdef` in `kernel/`.
- **Cooperative-only scheduling.** The RTOS is pre-emptive from day one;
  yielding is an optimisation, not the scheduling model. The unix
  profile's threads are cooperative in M5 only because the swap comes
  first: a timer-driven yield is the next step, and it reuses the same
  `hal_ctx_switch`.
- **Board conditionals in the kernel.** All CPU and board code lives in
  `hal/` and `boards/`. `kernel/` contains no inline assembly and no
  register addresses.
- **Recursive mutexes.** A task that locks a mutex it already holds panics.
  Recursion hides a design mistake; the guide explains why real kernels
  offer it anyway.
- **`...FromISR` twins of every call.** A give never blocks, so it is safe
  from interrupt context by construction and needs no second name. Calls
  that block refuse to run from an interrupt handler. The FreeRTOS
  compatibility layer adds the twin names because its readers expect them.
- **One vector per interrupt line.** On Cortex-M every external line enters
  the same C function and dispatches through a registered handler, so a
  port needs no generated vector table. On Cortex-A the GIC's acknowledge
  register names the line, and a handler table dispatches on it.
- **Board-private interrupt controllers.** The Cortex-A port speaks GICv2
  only. A controller designed for one board (the BCM2836 of the Raspberry
  Pi) would be a driver with nothing to carry over to the next board.
- **Board-specific tick constants.** The Cortex-A tick is derived from
  CNTFRQ at boot, not from a frequency compiled into the board file.
- **Running with the MMU off.** The unix kernel turns translation on in
  its bootstrap, before the first C instruction, and never runs with it
  off again. The bootstrap maps only its own section, under both
  addresses, and jumps to the kernel's link address in the high half;
  the full map is written in C on the kernel's own table (ADR 0004).
- **A kernel that shares an address space with its programs.** The
  kernel lives in TTBR1 and programs in TTBR0, so a program's table
  never contains the kernel and a wild pointer from a program is a
  fault with the address, not a corrupted kernel.
- **Trusting a user pointer.** A system call copies what it needs into
  the kernel, bounded to a length the kernel decides, before it uses
  it; the user's table is active during the call and nothing in it is
  assumed to be what the program says.
- **Copy-on-write finer than a section.** Fork first shared sections,
  read-only in both tables, and the first write copied one 1 MB section
  (M8): a 4-byte store copied a megabyte. Second-level tables (4 KB
  pages) then made the copy one page (`hal/mmu.c`, `k_page.c`); the
  mechanism did not change, only the unit, which is why the section
  version was worth building first.
- **Making the last owner writable.** When the second side of a fork
  writes a page the first side already copied, its entry is made
  writable where it is. When the first side copies, the second side's
  entry stays read-only until it writes too: finding that table would
  mean walking every process's table on every copy, for a memcpy that
  happens once per shared page. Not worth it at eight processes.
- **Priorities and timers that wake a process.** The unix
  scheduler (M8) is round robin with a time slice: every RUNNING process
  gets `K_PROC_QUOTA_TICKS` ticks, a process blocks in `wait` and in
  `sleep`, and nothing wakes one but a child's exit or the end of its
  sleep. That is enough to teach the switch, which is the lesson;
  priorities come with something that needs them (a shell).
- **A pipe that blocks a partial write.** A write that does not fit
  puts nothing in and waits for room; a write longer than the pipe is
  refused, since it would wait forever. Writing what fits and waiting
  for the rest needs a call that remembers what it did, and a call that
  blocks is restarted here, not resumed (docs/manual.scrbl, "Unix:
  waiting for the other side"), so it may have done nothing.
- **A `select` with a timeout, and `poll`.** `select` puts the process
  on the wait list of every pipe it asked about and blocks it; the
  first wake restarts the call, which looks at every descriptor again
  and so needs nothing removed from any list. A timeout would need a
  process on a pipe's list and on the tick's at once, and a wake from
  one that takes it off the other; `poll` is `select` with another
  shape and comes with it.
- **A shell with quotes, redirection and pipes.** The shell
  (unix/examples/sh.c) cuts a line at spaces into words, runs a word
  as a program under `/bin`, and is driven through a pipe on its
  standard input. Quoting needs a tree of words, redirection is
  `dup2` on a parsed token and a pipe between programs is a pipe made
  before the fork; all three are exercises on the pieces that are
  here, and the shell is kept small enough to read in one sitting.
- **Detecting a deadlock.** A process blocked on a pipe with nothing
  else left to run ends the run: `k_proc_run` returns, and the family
  is reaped. Nothing says why.
- **A thread that is not a process.** A thread is a process that shares
  its creator's address space (a `k_space`: the table and a count) and
  gets a stack mapped by the kernel. It is scheduled, reaped and
  waited for like any process, so `pthread_join` is `waitpid`; it
  cannot `exec`, since the image is not its own to replace.
- **Anything between two threads.** No two threads run at once (one
  core, no preemption inside the kernel), so a write is never seen
  half done: there is no mutex and no thread-local storage. Both come
  with a second core or an interrupt that runs a thread, not before.
- **errno.** A POSIX call that fails returns -1; the kernel's result
  says nothing more. The layer is a set of names for the system calls,
  not a C library.
- **A process switch inside a system call.** Preemption happens only
  when the tick interrupts user mode; a system call runs to its end.
  This is why the unix kernel needs no locks yet, and it stays until
  something runs long inside the kernel; kernel preemption belongs with
  a second core.
- **A general kernel allocator.** Sections of the process arena are
  one bit each in a 32-bit word (M7). It is not a page allocator and
  not a malloc, and it does not pretend to be: when the kernel needs a
  heap, that is a module of its own with a lesson, not a bitmap that
  grew.
- **Symlinks and "." and "..".** Directories came in M8 (2) once the
  vnode, the mount table and the open file description were each one
  lesson: a path is walked one component at a time by the file system
  that owns it, and a directory is a list of names that a read returns.
  What is still left out is the way back up: "." and ".." need a parent
  (a second name for the same vnode, or a walk that remembers where it
  came from), and symlinks need a loop limit. Both come with a writable
  file system, which needs a parent to create in.
- **A separate `init`.** The kernel spawns `/bin/user_hello` from its
  own code. An init process, started by exec from the file system, is
  a lesson of M8 once there is a writable root to run it from.
- **Taking the address of a label the compiler sees no jump to.** The
  kernel resumes a program's caller at a C label whose address is handed
  to an empty `asm goto` that names the label as a target. Without the
  goto the compiler folds the address to the function's entry, and every
  exit re-enters the function with whatever registers the program left.
  The resume point also declares every register clobbered: a program
  returns with r0 to r12 and the flags all its own, and a value the
  compiler kept in one of them across the call is read back as garbage
  otherwise.
- **One attribute for everything.** RAM is cacheable, peripherals are
  not; a mapping without the device attributes is a bug the cache
  makes invisible until the hardware is real.

## Build system

- **make, cmake, autotools, shell scripts.** `tools/build.rkt` is the only
  build entry point: it compiles, links, runs QEMU and runs the smoke tests.
- **Generated header soup.** Configuration is one header per kernel
  (`k_config.h`) plus one per board.

## Where legacy is allowed

The `compat/` layers are the one place history is welcome. Every
FreeRTOS or POSIX function there carries a comment explaining the wart it
reproduces and why. That keeps the kernels clean and still teaches readers
what they will meet in industry.

The FreeRTOS layer reproduces these and no others:

- **Heap allocation in the API.** `xTaskCreate`, `xQueueCreate` and the
  other `Create` functions do not exist; only the `...Static` variants do,
  as in FreeRTOS with `configSUPPORT_DYNAMIC_ALLOCATION` set to 0.
- **Priorities that count upwards.** FreeRTOS gives idle priority 0 and
  higher numbers to more important tasks. The layer converts; the demo
  shows how easily the flip is got wrong.
- **One handle type for semaphore and mutex.** `xSemaphoreTake` looks at a
  kind field at run time. The kernel keeps `k_sem` and `k_mutex` apart.
- **Queues that copy.** FreeRTOS copies `item_size` bytes on every send.
  The layer rebuilds that from two semaphores and a ring over a kernel
  queue that passes pointers.
- **`...FromISR` twins.** Every one of them sets
  `pxHigherPriorityTaskWoken` to false, because a wake from an interrupt
  already pends the context switch.

It does not reproduce a recursive mutex: `xSemaphoreTake` on a mutex the
caller holds panics, exactly as `k_mutex_lock` does.

The AUTOSAR OS layer (`rtos/compat/autosar`) reproduces these and no others:

- **Tasks that are declared, not created.** A task is a control block
  and a stack written once in the configuration. Every activation makes
  one kernel task run the body over that stack; the stack is reused.
  Only one activation may be pending, where the standard allows a
  configured limit above one.
- **Basic and extended tasks.** Only an extended task may call
  `WaitEvent`; a basic task that does gets `E_OS_ACCESS`, although
  every control block here carries an event group anyway.
- **Events that stay set.** `WaitEvent` returns when any bit of the mask
  is set and leaves the bits alone; `ClearEvent` is a separate call,
  and `SetEvent` to a suspended task is `E_OS_STATE`.
- **Resources with a priority ceiling.** The ceiling is configured,
  stored, and not used: the kernel's mutex inherits the priority of its
  waiters, which needs no configuration. The rules that do not depend on
  the ceiling are kept: release in reverse order, no double take, only
  the owner releases.
- **Alarms that expire in interrupt context.** The counter is the kernel
  tick; the alarm list is walked from the tick hook. `IncrementCounter`
  exists and does nothing, because the tick already counts.
- **Spinlocks on one core.** The spin is a critical section, since a
  spinning task would never let the holder run. The deadlock checks are
  the point and are kept: a lock taken twice is
  `E_OS_INTERFERENCE_DEADLOCK`, a lock taken out of order is
  `E_OS_NESTING_DEADLOCK`.
- **Three pairs of interrupt calls.** `SuspendOSInterrupts` is the same
  as `SuspendAllInterrupts` here, because this port has no category 1
  handler to leave running. The nesting of the `Suspend`/`Resume` pairs
  is counted by the layer.
- **Call levels.** Services that must not run at interrupt level return
  `E_OS_CALLLEVEL`; services that must return the standard's own code
  do, so that `ErrorHook` sees what a real OS would report.

It does not implement schedule tables, OS-application protection, or
the per-switch hooks `PreTaskHook` and `PostTaskHook` (the kernel has no
switch hook; they expand to nothing). `StartupHook`, `ShutdownHook` and
`ErrorHook` are weak definitions that an application overrides.
