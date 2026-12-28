#lang scribble/manual
@(require scribble/example)

@title{turlamai-os}
@author{Ji Ren}

A two-profile teaching operating system that runs on real hardware: an RTOS
for Cortex-M4 boards (STM32F4) and a Unix-style kernel for Cortex-A7 boards
(i.MX6ULL). Both share one hardware abstraction layer and one build tool.

@table-of-contents[]

@section{Getting started}

Build and run a profile under QEMU:

@racketmod[
racket
racket tools/build.rkt build rtos
racket tools/build.rkt run   rtos
racket tools/build.rkt test
]

@section[#:tag "guide"]{Guide}

The guide is written milestone by milestone (see @filepath{docs/ROADMAP.md}).

@subsection{Milestone 1: boot and the first context switch}

@itemize[
 @item{@secref["guide-rtos-m1"] runs a fixed-priority pre-emptive scheduler on
  a Cortex-M4 under QEMU.}
 @item{@secref["guide-unix-m1"] boots a Cortex-A7 and reports uptime from
  the system timer.}
]

@subsection[#:tag "guide-rtos-m1"]{RTOS: boot and scheduler}

Sources to read, in order:

@itemize[
 @item{@filepath{hal/arm-m/startup.S}: vector table, @tt{.data} copy,
  @tt{.bss} clear, FPU enable, call to @racket[kmain].}
 @item{@filepath{hal/arm-m/arm-m.c}: SysTick as the kernel tick and the
  millisecond time base.}
 @item{@filepath{kernel/rtos/k_sched.c}: one ready list per priority,
  priority scan, time slicing, waking of sleeping tasks.}
 @item{@filepath{kernel/rtos/k_task.c}: static task pool and the initial
  exception frame laid out by @racket[k_task_create].}
 @item{@filepath{hal/arm-m/port.S}: the PendSV handler that saves and restores
  the software frame and the floating-point frame.}
]

@subsection[#:tag "guide-unix-m1"]{Unix: boot on Cortex-A7}

Sources to read, in order:

@itemize[
 @item{@filepath{hal/arm-a/startup.S}: core parking, per-mode stacks, VBAR,
  exception vectors.}
 @item{@filepath{hal/arm-a/arm-a.c}: HAL for ARMv7-A and fault reporting.}
 @item{@filepath{boards/raspi2/board.c}: PL011 console and the 1 MHz system
  timer.}
]

@section[#:tag "reference"]{Reference}

@section[#:tag "ref-hal"]{HAL}

@defproc[(hal_console_putc [c char?]) void?]{Writes one character to the
console.}

@defproc[(hal_critical_enter) boolean?]{Masks interrupts and returns whether
they were enabled before.}

@defproc[(hal_critical_exit [prev boolean?]) void?]{Restores the interrupt
mask saved by @racket[hal_critical_enter].}

@defproc[(hal_context_switch) void?]{Pends a context switch.}

@defproc[(hal_millis) uint32?]{Milliseconds since boot.}

@defproc[(hal_panic [fmt string?] ...) void?]{Prints a message and spins with
interrupts masked.}

@section[#:tag "ref-rtos"]{RTOS API}

@defproc[(k_task_create [name string?] [prio byte?] [entry procedure?]
[arg any/c] [stack vector?] [stack_words exact-nonnegative-integer?])
task?]{Creates a task on a caller-provided stack. Priority 0 is the highest.}

@defproc[(k_start) void?]{Starts the scheduler and never returns.}

@defproc[(k_yield) void?]{Moves the current task to the tail of its priority
level and switches.}

@defproc[(k_sleep [ticks exact-nonnegative-integer?]) void?]{Blocks for the
given number of kernel ticks.}

@defproc[(k_ticks) uint32?]{Tick counter since boot.}
