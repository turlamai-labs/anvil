#lang scribble/manual
@(require scribble/example)

@title{anvil}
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

@subsection{Milestone 2: waiting and interrupt handlers}

@itemize[
 @item{@secref["guide-rtos-m2"] adds semaphores, priority-inheriting
  mutexes, queues and interrupt registration to the RTOS profile.}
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

@subsection[#:tag "guide-rtos-m2"]{RTOS: waiting without polling}

Milestone 2 adds the three primitives every RTOS is built from. Read
@filepath{kernel/rtos/k_sync.c} top to bottom; the wait-list helpers come
first and everything else is expressed through them.

@itemize[
 @item{A @bold{wait list} is a singly linked list ordered by effective
  priority, FIFO among equals. A task that blocks leaves the ready list and
  joins exactly one wait list; the object's give path moves it back.}
 @item{@racket[k_sem] counts, or hands itself to the first waiter. A give
  from an interrupt handler is safe because it never blocks: it wakes the
  waiter and pends the switch exception.}
 @item{@racket[k_mutex] is non-recursive and inherits priority: when a
  higher-priority task blocks on it, the owner's effective priority is raised
  before the waiter stops being runnable. The demo prints the owner's
  effective priority at release; it is the waiter's priority, not its own.}
 @item{@racket[k_queue] stores pointers in caller-provided slots. Senders
  and receivers each have a wait list; a receive wakes one sender and a send
  wakes one receiver.}
 @item{Interrupt lines are registered with @racket[hal_irq_attach] and the
  Cortex-M vector table routes every external line through one C entry,
  @racket[hal_irq_isr]. PendSV and SysTick run at the lowest priorities so a
  give from a peripheral interrupt takes effect as soon as the handler
  returns.}
]

The demo in @filepath{kernel/rtos/kmain.c} runs all four in a deterministic
order; @tt{racket tools/build.rkt test} asserts that order.

@section[#:tag "reference"]{Reference}

@section[#:tag "ref-hal"]{HAL}

@defproc[(hal_console_putc [c char?]) void?]{Writes one character to the
console.}

@defproc[(hal_critical_enter) boolean?]{Masks interrupts and returns whether
they were enabled before.}

@defproc[(hal_critical_exit [prev boolean?]) void?]{Restores the interrupt
mask saved by @racket[hal_critical_enter].}

@defproc[(hal_context_switch) void?]{Pends a context switch.}

@defproc[(hal_in_isr) boolean?]{True inside an interrupt handler. Blocking
calls check this and panic.}

@defproc[(hal_irq_init) void?]{Sets the priority of the switch and tick
exceptions. Call once before attaching any line.}

@defproc[(hal_irq_attach [irq exact-nonnegative-integer?] [handler procedure?]) void?]{Routes
an interrupt line to a handler and enables the line.}

@defproc[(hal_irq_pend [irq exact-nonnegative-integer?]) void?]{Forces an
interrupt line pending, as a peripheral assertion would.}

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

@subsection{Synchronisation}

Every blocking call takes a timeout in ticks: @racketid{K_WAIT_FOREVER} or
a count. It returns @racketid{#f} on timeout and must not be called from an
interrupt handler.

@defproc[(k_sem_init [s k_sem?] [initial exact-nonnegative-integer?]
[limit exact-positive-integer?]) void?]{Initialises a counting semaphore.}

@defproc[(k_sem_take [s k_sem?] [timeout exact-nonnegative-integer?]) boolean?]{Waits
for one count.}

@defproc[(k_sem_give [s k_sem?]) void?]{Releases one count or hands the
semaphore to the first waiter. Safe from interrupt context.}

@defproc[(k_sem_count [s k_sem?]) exact-nonnegative-integer?]{Current count.}

@defproc[(k_mutex_init [m k_mutex?]) void?]{Initialises an unlocked mutex.}

@defproc[(k_mutex_lock [m k_mutex?] [timeout exact-nonnegative-integer?]) boolean?]{Locks,
raising the owner's priority while waiting. Locking a mutex already held
panics: the mutex is not recursive.}

@defproc[(k_mutex_unlock [m k_mutex?]) boolean?]{Unlocks and hands ownership
to the first waiter. Returns @racketid{#f} if the caller is not the owner.}

@defproc[(k_queue_init [q k_queue?] [slots vector?] [cap exact-positive-integer?]) void?]{Initialises
a queue over caller-provided pointer slots.}

@defproc[(k_queue_send [q k_queue?] [item any/c] [timeout exact-nonnegative-integer?]) boolean?]{Sends
at the tail, blocking while full. From an interrupt handler it only
succeeds when a slot is free.}

@defproc[(k_queue_recv [q k_queue?] [item (or/c #f box?)] [timeout exact-nonnegative-integer?]) boolean?]{Receives
from the head; stores the pointer in @racket[item] when it is a box.}

@defproc[(k_queue_count [q k_queue?]) exact-nonnegative-integer?]{Items
queued.}
