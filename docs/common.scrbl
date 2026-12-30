#lang scribble/manual

;; Shared part of both manuals: what a kernel is, what an operating
;; system is, how the repository is laid out and how to build. Each track
;; manual includes this file as its first chapter and then goes its own
;; way; the HAL reference lives in hal.scrbl next to it. Each included
;; file is a titled document, which the including manual shows as a chapter.


@title[#:tag "guide"]{Guide}

This repository holds two operating systems for Arm boards: Anvil, a
fixed-priority pre-emptive RTOS for Cortex-M4 microcontrollers (STM32F4),
and Bellows, a Unix-style kernel for Cortex-A7 application processors
(QEMU virt today, i.MX6ULL next). They are two systems, not two
configurations of one: they share nothing above the hardware abstraction
layer.

@section{Getting started}

Build and run a track under QEMU from the repository root:

@racketmod[
racket
racket tools/build.rkt build rtos
racket tools/build.rkt run   rtos
racket tools/build.rkt build unix
racket tools/build.rkt run   unix
racket tools/build.rkt test
]

@tt{test} checks the layering, builds both tracks and boots each under
QEMU against the lines it must print. It is what the CI runs; a change
is done when it passes.

@section[#:tag "guide-layers"]{Kernel and operating system}

The repository is laid out so that the difference between a kernel and
an operating system is a directory boundary:

@verbatim{
user programs   rtos/examples, unix/examples, the shell
services        rtos/compat, unix/compat/posix
kernel          rtos/kernel  or  unix/kernel
hardware        hal, and the board files inside each track
}

@itemize[
 @item{The @bold{kernel} is the part that manages the CPU, memory and
  interrupts directly: scheduling, synchronisation, address spaces,
  system calls. In Anvil it is exactly one directory,
  @filepath{rtos/kernel} or @filepath{unix/kernel}, and the layering
  check (@tt{racket tools/build.rkt check}) forbids it from touching a
  register or reaching into the other track.}
 @item{The @bold{operating system} is the kernel plus what it offers
  on top: the compatibility layers that give the kernel its FreeRTOS,
  AUTOSAR OS or POSIX names, the libraries, the shell, the example
  programs. The kernel is the core of an OS, not the whole of it.}
]

The two tracks show two ways an OS grows around its kernel:

@itemize[
 @item{Anvil is ``kernel as system'': user code is linked into
  the same image as the kernel, and the service layer is thin (the
  FreeRTOS and AUTOSAR OS names for the kernel's own calls).}
 @item{Bellows is a kernel with a user world above it: programs are
  separate ELF files, the kernel loads them into their own address
  spaces, and the service layer is a POSIX library, a file system and a
  shell.}
]

@subsection[#:tag "guide-rtos"]{Track 1: Anvil}

A fixed-priority pre-emptive RTOS for Cortex-M4. Read it in this order;
each step uses only what the steps before it introduced. One idea per
file, and each file includes only what the layers beneath it provide.

@itemize[
 @item{Boot and the scheduler: @filepath{hal/arm-m/startup.S} brings the
  chip to C, @filepath{hal/hal.h} is the whole interface the kernel is
  allowed to see, and @filepath{hal/arm-m/port.S} switches stacks.}
 @item{@filepath{rtos/kernel/k_task.h}: the task control block. Every
  blocking state is a field here, so read it before anything that blocks.}
 @item{@filepath{rtos/kernel/k_sched.c}: ready lists, the tick and the
  choice of the next task.}
 @item{@filepath{rtos/kernel/k_wait.c}: wait lists and deadlines. This is
  the one mechanism every primitive below is built from; it is kernel
  private and nothing outside @filepath{rtos/kernel} includes it.}
 @item{One primitive per file, shortest first: @filepath{k_sem.c},
  @filepath{k_mutex.c}, @filepath{k_queue.c}, @filepath{k_event.c},
  @filepath{k_pool.c}, @filepath{k_timer.c} under @filepath{rtos/kernel/}.
  Each header states the rule the primitive adds on top of
  @filepath{k_wait.c}; the timer is the one that runs its callbacks from
  a kernel task of its own.}
 @item{@filepath{rtos/examples/}: one lesson per file, in the order
  @filepath{demos.h} lists them. @filepath{main.c} only starts them.
  @filepath{demo_tickless.c} is the one to read together with the idle
  loop in @filepath{k_task.c}: it shows the tick stopped while the
  processor sleeps.}
 @item{@filepath{rtos/compat/freertos/}: the FreeRTOS names for everything
  above, one header and one source file each. Read it last, or first if
  you already know FreeRTOS.}
 @item{@filepath{rtos/compat/autosar/}: the AUTOSAR OS (ISO 17356-3) names for
  everything above, one concept per file. Read it after FreeRTOS; the
  two together show what a legacy API costs and what it buys.}
]

The manual for this track is @filepath{rtos/docs/manual.scrbl}.

@subsection[#:tag "guide-unix"]{Track 2: Bellows}

A Unix-style kernel for Cortex-A7. Read it in this order:

@itemize[
 @item{Boot on Cortex-A7: @filepath{hal/arm-a/startup.S} parks the
  second core, sets per-mode stacks and the vector base;
  @filepath{hal/arm-a/arm-a.c} is the ARMv7-A half of the HAL;
  @filepath{unix/boards/virt/board.c} is the board: console, interrupt
  controller addresses, counter.}
 @item{The interrupt path: @filepath{hal/arm-a/gicv2.c},
  @filepath{hal/arm-a/gtimer.c} and interrupt registration through
  @filepath{hal/hal.h}.}
 @item{Translation: @filepath{hal/arm-a/mmu.c} builds and
  loads page tables; the kernel runs in the high half of the address
  space.}
 @item{User mode: user mode and the system call entry in
  @filepath{hal/arm-a/arm-a.c}; the call numbers in
  @filepath{unix/kernel/k_proc.h}.}
 @item{@filepath{unix/kernel/k_thread.c}: kernel threads and context
  switches (@filepath{hal/arm-a/context.S}).}
 @item{@filepath{unix/kernel/k_elf.c}: the loader, one function per
  program header.}
 @item{@filepath{unix/kernel/k_proc.c}: processes, @tt{fork}, @tt{exec},
  @tt{wait}, the scheduler. The largest file in the kernel; read it
  after the two above.}
 @item{@filepath{unix/kernel/k_vfs.c}, @filepath{k_file.c},
  @filepath{k_pipe.c}: paths, open files, pipes. Then
  @filepath{k_romfs.c} and @filepath{k_ramfs.c}, the two file systems.}
 @item{@filepath{unix/compat/posix/}: the POSIX names, static inline
  functions over the system calls.}
 @item{@filepath{unix/examples/}: @filepath{user_hello.c} is the
  lesson program, one argument per lesson; @filepath{sh.c} is the
  shell.}
]

The manual for this track is @filepath{unix/docs/manual.scrbl}.

@section{Milestones}

Each milestone ends with a working image under QEMU and a smoke test in
@filepath{tools/build.rkt} (@filepath{docs/ROADMAP.md} has the full list).

@itemize[
 @item{Anvil. M1: boot and the first context switch. M2: waiting,
  semaphores, priority-inheriting mutexes, queues, event groups, memory
  pools, interrupt handlers. M3: the FreeRTOS API on the same kernel.
  M4: the AUTOSAR OS API on the same kernel. M5: tickless idle, the
  tick stopped while the processor sleeps. M6: software timers, their
  callbacks run by one kernel task.}
 @item{Bellows. M1: boot on Cortex-A7. M2: the interrupt path. M3:
  translation. M4: user mode. M5: kernel threads. M6: loading an ELF,
  processes. M7: files. M8: scheduling, directories, copy on write, a
  RAM file system, the POSIX layer, 4 KB pages. M9: blocking pipes, a
  shell, @tt{sbrk}, @tt{select}. M10: tickless idle, the tick stopped on
  the generic timer while every process sleeps. M11: signals and alarms,
  a handler entered through a trampoline and the registers kept by the
  kernel. M12: directories a program can make, the working directory
  and the removal of a file. M13: a shell with pipes, redirection, a
  working directory of its own and background jobs. M14: @tt{stat}, a
  directory listing, @tt{ls} and a heap over @tt{sbrk}. M15: a disk over
  virtio-blk, the block layer and @tt{lseek}. M16: a file system on the
  disk, its format written by the build tool and read by the kernel.
  M17: a program on the disk, loaded through the vnode. M18: the
  environment, carried by execve and kept by the shell. M19: names of
  a file, linked and renamed. M20: a file mapped into memory, private
  and shared. M21: the futex, and a mutex and a condition variable over
  it. M22: the page cache, one copy of a file's page for every reader
  and every mapping. M23: errno, and the thread's own block it lives
  in. M24: a file's size, ftruncate and truncate and fsync. M25: a time
  limit on waiting, select_timeout. M26: the detached thread. M27:
  appending, and names that fit. M28: symbolic links. M29: the clock
  and sleeping. M30: mounting at run time. M31: the tools over the
  calls.}
]
