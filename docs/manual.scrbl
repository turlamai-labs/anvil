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

@subsection{Module map and reading order}

One idea per file, and each file includes only what the layers beneath it
provide (@tt{racket tools/build.rkt check} enforces the layering). Read the
RTOS profile in this order; each step uses only what the steps before it
introduced.

@itemize[
 @item{@secref["guide-rtos-m1"]: @filepath{hal/arm-m/startup.S} brings the
  chip to C, @filepath{hal/hal.h} is the whole interface the kernel is
  allowed to see, and @filepath{hal/arm-m/port.S} switches stacks.}
 @item{@filepath{kernel/rtos/k_task.h}: the task control block. Every
  blocking state is a field here, so read it before anything that blocks.}
 @item{@filepath{kernel/rtos/k_sched.c}: ready lists, the tick and the
  choice of the next task.}
 @item{@filepath{kernel/rtos/k_wait.c}: wait lists and deadlines. This is
  the one mechanism every primitive below is built from; it is kernel
  private and nothing outside @filepath{kernel/rtos} includes it.}
 @item{One primitive per file, shortest first: @filepath{k_sem.c},
  @filepath{k_mutex.c}, @filepath{k_queue.c}, @filepath{k_event.c},
  @filepath{k_pool.c} under @filepath{kernel/rtos/}. Each header states
  the rule the primitive adds on top of @filepath{k_wait.c}.}
 @item{@filepath{examples/rtos/}: one lesson per file, in the order
  @filepath{demos.h} lists them. @filepath{main.c} only starts them.}
 @item{@filepath{compat/freertos/}: the FreeRTOS names for everything
  above, one header and one source file each. Read it last, or first if
  you already know FreeRTOS.}
]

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
  mutexes, queues, event groups, memory pools and interrupt registration
  to the RTOS profile.}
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

Milestone 2 adds the primitives every RTOS is built from. Start with
@filepath{kernel/rtos/k_wait.c}: the wait-list helpers come first and
every primitive is expressed through them.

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
 @item{@racket[k_event] is a word of bits that tasks wait on. A waiter asks
  for all or any of a set of bits. One @racket[k_event_set] can release
  several tasks; with clear-on-exit the consumed bits are cleared before the
  waiter resumes, so an event is delivered to exactly one task even when
  several wait for the same bits. This is the difference between an event
  and a flag: an event is consumed.}
 @item{@racket[k_mempool] hands out fixed-size blocks from caller-provided
  storage. The free list is threaded through the blocks themselves, so the
  pool has no side table. A free wakes one blocked allocator, and a double
  free panics at the call that made it instead of corrupting a list later.}
 @item{Interrupt lines are registered with @racket[hal_irq_attach] and the
  Cortex-M vector table routes every external line through one C entry,
  @racket[hal_irq_isr]. PendSV and SysTick run at the lowest priorities so a
  give from a peripheral interrupt takes effect as soon as the handler
  returns.}
]

The lessons in @filepath{examples/rtos/} run all six in a deterministic
order; @tt{racket tools/build.rkt test} asserts that order.

@subsection[#:tag "guide-rtos-m3"]{RTOS: the same kernel through the FreeRTOS API}

@filepath{compat/freertos/} is the one directory where history is welcome.
It gives the FreeRTOS names to the primitives of milestone 2 so that a
reader who already knows FreeRTOS can start from what they know and read
backwards, and so that code written for FreeRTOS compiles against a kernel
small enough to read in an afternoon. The headers mirror FreeRTOS's own
(@filepath{FreeRTOS.h}, @filepath{task.h}, @filepath{queue.h},
@filepath{semphr.h}, @filepath{event_groups.h}); each has one
@filepath{.c} file.

The mapping, in the order the demo @filepath{examples/rtos/demo_freertos.c}
uses it:

@tabular[#:sep @hspace[2]
         #:column-properties '(left left left)
         #:row-properties '(((#:alignment left)))]{
 @list[
  @list[@elem{@bold{FreeRTOS call}} @elem{@bold{anvil call}} @elem{@bold{Where the difference lives}}]
  @list[@elem{@racket[xTaskCreateStatic]} @elem{@racket[k_task_create]}
        @elem{priority direction flipped: 0 is lowest for FreeRTOS, highest for anvil}]
  @list[@elem{@racket[vTaskDelay]} @elem{@racket[k_sleep]} @elem{same ticks}]
  @list[@elem{@racket[taskENTER_CRITICAL]} @elem{@racket[hal_critical_enter]}
        @elem{nesting counted by the compat layer}]
  @list[@elem{@racket[xQueueCreateStatic], @racket[xQueueSend], @racket[xQueueReceive]}
        @elem{two @racket[k_sem] and a ring}
        @elem{FreeRTOS copies items; anvil's @racket[k_queue] passes pointers}]
  @list[@elem{@racket[xSemaphoreTake], @racket[xSemaphoreGive]}
        @elem{@racket[k_sem_take] / @racket[k_mutex_lock]}
        @elem{one handle type, dispatched on a kind field}]
  @list[@elem{@racket[xEventGroupWaitBits]} @elem{@racket[k_event_wait]}
        @elem{return value: bits that satisfied the wait, not the whole group}]
  @list[@elem{@racket[vTaskStartScheduler]} @elem{@racket[k_start]} @elem{}]
 ]
}

Three things FreeRTOS does that the compat layer deliberately does not:

@itemize[
 @item{@racket[xTaskCreate], @racket[xQueueCreate] and the other
  @racket[Create] functions allocate from a heap. Only the
  @racketid{...Static} variants exist here, as they do in FreeRTOS with
  @racketid{configSUPPORT_DYNAMIC_ALLOCATION} set to 0.}
 @item{A FreeRTOS mutex is recursive. Locking an anvil mutex twice panics.}
 @item{@racket[pxHigherPriorityTaskWoken] is accepted and always set to
  false: a wake from an interrupt pends the context switch itself.}
]

The priority flip is the one that bites. @filepath{demo_freertos.c} gives
its tasks FreeRTOS priorities near @racketid{configMAX_PRIORITIES}; with
small numbers they would sit below the CPU-bound task of lesson 1 and
never run.

@subsection{Milestone 3: the FreeRTOS API on the same kernel}

@itemize[
 @item{@secref["guide-rtos-m3"] maps every FreeRTOS call to the anvil
  primitive it lands on and lists what the compat layer leaves out.}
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

@subsection{Event groups}

Bits 0 through 23 of a word; @racketid{K_EVENT_ALL_MASK} is every valid bit.

@defproc[(k_event_init [e k_event?]) void?]{Initialises an event group with
no bits set.}

@defproc[(k_event_set [e k_event?] [flags exact-nonnegative-integer?]) void?]{Sets
bits and wakes every waiter whose condition they complete. Safe from
interrupt context.}

@defproc[(k_event_clear [e k_event?] [flags exact-nonnegative-integer?]) void?]{Clears
bits. Safe from interrupt context.}

@defproc[(k_event_wait [e k_event?] [flags exact-positive-integer?] [all boolean?]
[clear_on_exit boolean?] [timeout exact-nonnegative-integer?]) exact-nonnegative-integer?]{Waits
until every (@racket[all] true) or any of @racket[flags] is set. Returns the
bits that satisfied the wait, or 0 on timeout.}

@defproc[(k_event_get [e k_event?]) exact-nonnegative-integer?]{Current bits.}

@subsection{Memory pools}

@defproc[(k_mempool_init [p k_mempool?] [storage any/c] [block_size exact-positive-integer?]
[blocks exact-positive-integer?]) void?]{Carves @racket[blocks] blocks out
of caller-provided storage. @racket[block_size] must be a multiple of the
pointer size and @racket[storage] must be pointer-aligned.}

@defproc[(k_mempool_alloc [p k_mempool?] [timeout exact-nonnegative-integer?])
(or/c #f any/c)]{Takes a block, blocking while the pool is empty. From an
interrupt handler only a zero timeout succeeds.}

@defproc[(k_mempool_free [p k_mempool?] [block any/c]) void?]{Returns a
block and wakes the first waiter. Panics on a block that is not from this
pool or is already free. Safe from interrupt context.}

@defproc[(k_mempool_available [p k_mempool?]) exact-nonnegative-integer?]{Free
blocks.}

@section[#:tag "ref-compat"]{FreeRTOS compatibility}

The signatures follow FreeRTOS; the types are the ones defined in
@filepath{compat/freertos/FreeRTOS.h}. Every function below is a direct
call into the RTOS API above; see @secref["guide-rtos-m3"] for the
mapping and the differences.

@defproc[(xTaskCreateStatic [fn procedure?] [name string?] [stack_depth exact-positive-integer?]
[param any/c] [prio exact-nonnegative-integer?] [stack vector?] [tcb any/c])
(or/c #f task?)]{Creates a task. @racket[prio] follows FreeRTOS: 0 is the
lowest, @racketid{configMAX_PRIORITIES} minus one the highest. The TCB
argument is accepted and not used.}

@defproc[(vTaskDelay [ticks exact-nonnegative-integer?]) void?]{Sleeps.}

@defproc[(xQueueCreateStatic [len exact-positive-integer?] [item_size exact-positive-integer?]
[storage bytes?] [buf queue?]) queue?]{Creates a queue that copies
@racket[item_size] bytes per item into @racket[storage].}

@defproc[(xQueueSend [q queue?] [item any/c] [timeout exact-nonnegative-integer?]) boolean?]{Sends
a copy of @racket[item].}

@defproc[(xQueueReceive [q queue?] [buffer box?] [timeout exact-nonnegative-integer?]) boolean?]{Copies
the oldest item into @racket[buffer].}

@defproc[(xSemaphoreCreateMutexStatic [buf semaphore?]) semaphore?]{Creates
a non-recursive mutex.}

@defproc[(xSemaphoreTake [h semaphore?] [timeout exact-nonnegative-integer?]) boolean?]{Takes
a semaphore or locks the mutex, by kind.}

@defproc[(xSemaphoreGive [h semaphore?]) boolean?]{Gives a semaphore or
unlocks the mutex. From an ISR use the @racketid{FromISR} variants.}

@defproc[(xEventGroupWaitBits [h event?] [bits exact-positive-integer?] [clear_on_exit boolean?]
[wait_for_all boolean?] [timeout exact-nonnegative-integer?]) exact-nonnegative-integer?]{Waits
for bits; returns the bits that satisfied the wait, 0 on timeout.}
