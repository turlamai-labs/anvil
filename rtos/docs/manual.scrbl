#lang scribble/manual
@(require scribble/example)

@title{Anvil}
@author{Ji Ren}

A fixed-priority pre-emptive real-time operating system for Cortex-M4
microcontrollers, written to be read: one idea per file, every
primitive built on one wait list, and the FreeRTOS and AUTOSAR OS
names available on the same kernel. The shared introduction, the
kernel-versus-system chapter and the HAL reference are in
@filepath{docs/common.scrbl}.

@table-of-contents[]

@include-section["../../docs/common.scrbl"]

@section[#:tag "guide-rtos-m1"]{RTOS: boot and scheduler}

Sources to read, in order:

@itemize[
 @item{@filepath{hal/arm-m/startup.S}: vector table, @tt{.data} copy,
  @tt{.bss} clear, FPU enable, call to @racket[kmain].}
 @item{@filepath{hal/arm-m/arm-m.c}: SysTick as the kernel tick and the
  millisecond time base.}
 @item{@filepath{rtos/kernel/k_sched.c}: one ready list per priority,
  priority scan, time slicing, waking of sleeping tasks.}
 @item{@filepath{rtos/kernel/k_task.c}: static task pool and the initial
  exception frame laid out by @racket[k_task_create].}
 @item{@filepath{hal/arm-m/port.S}: the PendSV handler that saves and restores
  the software frame and the floating-point frame.}
]


@section[#:tag "guide-rtos-m2"]{RTOS: waiting without polling}

Milestone 2 adds the primitives every RTOS is built from. Start with
@filepath{rtos/kernel/k_wait.c}: the wait-list helpers come first and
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

The lessons in @filepath{rtos/examples/} run all six in a deterministic
order; @tt{racket tools/build.rkt test} asserts that order.

@section[#:tag "guide-rtos-m3"]{RTOS: the same kernel through the FreeRTOS API}

@filepath{rtos/compat/freertos/} is the one directory where history is welcome.
It gives the FreeRTOS names to the primitives of milestone 2 so that a
reader who already knows FreeRTOS can start from what they know and read
backwards, and so that code written for FreeRTOS compiles against a kernel
small enough to read in an afternoon. The headers mirror FreeRTOS's own
(@filepath{FreeRTOS.h}, @filepath{task.h}, @filepath{queue.h},
@filepath{semphr.h}, @filepath{event_groups.h}); each has one
@filepath{.c} file.

The mapping, in the order the demo @filepath{rtos/examples/demo_freertos.c}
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

@section[#:tag "guide-rtos-m4"]{RTOS: the same kernel through the AUTOSAR OS API}

@filepath{rtos/compat/autosar/} is the second place where history is welcome,
and it is a different kind of history. FreeRTOS is what people write;
AUTOSAR OS (ISO 17356-3, OSEK with extensions) is what car makers
certify. Its model is static to the point of being configured rather
than programmed: tasks are declared, never created; a task runs once per
activation; a basic task runs to completion, an extended task may wait
for events; shared data is protected by resources with a priority
ceiling; alarms on a counter activate tasks or set events. Every
object is written the way a generator would write it, as a list
expanded by X macros in the application's configuration.

The demo @filepath{rtos/examples/demo_autosar.c} is one configuration
block and three task bodies. It uses one-shot and periodic alarms, an
ISR that sets an event, an extended task that waits twice, a resource
and a spinlock. The mapping:

@tabular[#:sep @hspace[2]
         #:column-properties '(left left left)
         #:row-properties '(((#:alignment left)))]{
 @list[
  @list[@elem{@bold{AUTOSAR service}} @elem{@bold{anvil call}} @elem{@bold{Where the difference lives}}]
  @list[@elem{@racket[ActivateTask]} @elem{@racket[k_task_create]}
        @elem{an activation is one kernel task over the declared stack; the stack is reused}]
  @list[@elem{@racket[TerminateTask], @racket[ChainTask]} @elem{@racket[k_task_exit]}
        @elem{the control block, not the kernel task, keeps the state}]
  @list[@elem{@racket[WaitEvent], @racket[SetEvent]} @elem{@racket[k_event_wait], @racket[k_event_set]}
        @elem{the bits stay set until @racket[ClearEvent]; only extended tasks may wait}]
  @list[@elem{@racket[GetResource], @racket[ReleaseResource]} @elem{@racket[k_mutex_lock], @racket[k_mutex_unlock]}
        @elem{priority inheritance instead of a configured ceiling; released in LIFO order}]
  @list[@elem{@racket[SetRelAlarm], @racket[SetAbsAlarm], @racket[CancelAlarm]} @elem{a deadline walked from the tick hook}
        @elem{expiry runs in interrupt context, as the standard puts it}]
  @list[@elem{@racket[GetSpinlock], @racket[ReleaseSpinlock]} @elem{a short critical section}
        @elem{one core: the spin degenerates; the deadlock checks are kept}]
  @list[@elem{@racket[SuspendAllInterrupts], @racket[ResumeAllInterrupts]} @elem{@racket[hal_critical_enter]}
        @elem{nesting counted by the compat layer}]
  @list[@elem{@racket[StartOS]} @elem{@racket[k_start]} @elem{hooks, ISR table, autostarted alarms and tasks first}]
 ]
}

What the standard specifies that this port does not reproduce, and
why, is in @secref["guide-rtos-m4-gaps"]. The one rule a reader must
take away is the call level: the standard sorts every service by where
it may be called from (task, ISR level, hooks), and this port checks
the task and ISR levels and returns @racket[E_OS_CALLLEVEL] or the
standard's own error for the rest.

@subsection[#:tag "guide-rtos-m4-gaps"]{What the port leaves out}

@itemize[
 @item{@bold{Schedule tables.} An alarm with a cycle covers the periodic
  case; a schedule table is a list of such alarms on one timeline.}
 @item{@bold{Multiple activations.} A task that is already ready, running
  or waiting refuses a second @racket[ActivateTask] with
  @racket[E_OS_LIMIT]. The standard allows a configured limit above one.}
 @item{@bold{Priority ceilings.} The kernel's mutex inherits the
  priority of its waiters, which needs no configuration and is never
  wrong; the configured ceiling is stored and not used.}
 @item{@bold{Category 1 interrupts and OS-application protection.} No
  memory protection on this core, so @racket[SuspendOSInterrupts] is
  the same as @racket[SuspendAllInterrupts].}
 @item{@bold{Hooks that fire on every switch.} @racket[PreTaskHook] and
  @racket[PostTaskHook] expand to nothing: the kernel has no switch
  hook. @racket[StartupHook], @racket[ShutdownHook] and
  @racket[ErrorHook] are weak definitions the application overrides.}
 @item{@bold{A generated configuration.} The X-macro block stands in
  for the generator. It is written by hand in the demo, and it is
  short enough that a reader can see every object the OS will have.}
]

@section[#:tag "guide-rtos-m5"]{RTOS: sleeping without a tick}

A periodic tick is a bargain: the kernel always knows the time, and it
pays for that with one interrupt every millisecond, including the
thousands of milliseconds in a row when the only thing the processor
has to do is run the idle task. On a microcontroller that interrupt is
what keeps the core out of its low-power states. @secref["guide-rtos-m2"]
showed a task blocking without polling; this chapter does the same for
the whole processor: when nothing is ready, the idle task stops the tick.

The pieces, from the bottom up:

@itemize[
 @item{@filepath{hal/hal.h}, tickless idle. @racket[hal_tick_sleep] stops
  the periodic tick and loads the hardware timer once, for as many
  ticks as the kernel asked; @racket[hal_tick_wake] counts what passed
  while the tick was stopped and starts the periodic tick again. The
  board may put the processor into a deeper sleep state between the two
  through @racket[hal_board_sleep] and @racket[hal_board_wake]; the
  defaults in @filepath{hal/power.c} do nothing.}
 @item{@filepath{hal/arm-m/arm-m.c}: the SysTick one-shot. SysTick has a
  24-bit counter, so a single sleep can cover at most
  @tt{0xFFFFFF / cycles-per-tick} ticks (about one second at 16 MHz and
  1 kHz); the idle task simply asks again. An interrupt that arrives
  early (a key press, a peripheral) wakes the core; the ticks that passed
  are counted from the counter and the fraction of a tick that remains
  becomes the first, shorter period of the restarted tick, so time does
  not drift.}
 @item{@filepath{rtos/kernel/k_sched.c}: @racket[k_sched_next_wake] is
  the earliest deadline among the sleeping and timed-waiting tasks, and
  the smallest value a wake hook reports. The tick hook now receives the
  number of ticks that passed, since the idle task hands over the whole
  sleep in one call.}
 @item{@filepath{rtos/compat/autosar/os_alarms.c}: alarms live outside
  the task table, so the AUTOSAR layer registers a wake hook that
  returns the ticks until the next alarm expires; without it, the idle
  task would sleep through an alarm. This is the pattern every layer
  that keeps its own timers has to follow.}
 @item{@filepath{rtos/examples/demo_tickless.c}: the measurement. A
  task that is the only deadline in the system sleeps 300 ticks; the
  statistics from @racket[k_idle_stats] show the tick stopped for every
  tick of the sleep, with at most one tick interrupt per stop.}
]

The one subtlety is the stop itself. The idle task masks interrupts,
asks for the next deadline, has the HAL stop the tick and only then
executes the sleep instruction; if a tick interrupt had already become
pending between those steps, @racket[hal_tick_sleep] stops nothing and
returns @racketid{#f}, so a tick is never lost, only repeated. Under
QEMU the emulated SysTick may raise one extra interrupt when the one-shot
is started; it shows up as a stop of zero ticks in the statistics and
does not change what the lesson measures.

@itemize[
 @item{@bold{What a reader should take away.} A tickless idle is not a
  driver; it is a protocol between the scheduler, which knows the next
  deadline, and the HAL, which can turn it into one hardware timer. The
  wake hook is how a layer above the kernel adds deadlines without the
  kernel knowing what a timer object is.}
 @item{@bold{What is left for the hardware milestone.} A lower clock, a
  regulator or a stop mode with a wake-up timer belongs to the board,
  in @racket[hal_board_sleep]; QEMU has nothing to save, so this
  chapter stops at the sleep instruction.}
]

@section[#:tag "guide-rtos-m6"]{RTOS: software timers}

@secref["guide-rtos-m2"] gave a task a way to wait. A timer gives a
@italic{callback} a way to wait: "call this function in 700 ticks, and
then every 300 ticks", without a task and a stack per callback and
without an interrupt per timer. It is the mechanism under a debounce, a
blink, a timeout on a protocol and a periodic sample.

@filepath{rtos/kernel/k_timer.c} is three pieces, each one already seen:

@itemize[
 @item{The list of running timers in @racket[k_timer_start]: each entry
  holds a deadline, as a sleeping task does, and a period (0 for a
  one-shot). The scheduler's @racket[k_sched_next_wake] asks
  @racket[k_timer_next] for the earliest of them, so the tickless idle of
  @secref["guide-rtos-m5"] treats a timer like any other deadline and
  never sleeps past one.}
 @item{The tick's pass in @racket[k_timer_tick]: every timer whose
  deadline has passed is moved to the expired list and a semaphore is
  given. A periodic timer keeps its phase: its next deadline is a whole
  number of periods after the previous one, also when the tick jumped
  over several periods at once.}
 @item{The timer task: one kernel task of priority
  @racketid{K_TIMER_PRIO}, just above the idle task, that takes the
  semaphore and runs the callbacks one at a time in the order they
  expired.}
]

The consequence of the third piece is the rule of the whole chapter: a
timer callback runs in task context, not in the tick interrupt. It may
sleep, take a semaphore, post to a queue or stop a timer, which the
lesson does from inside a callback; what it may not do is assume it runs
at the deadline. A callback that blocks delays every callback behind
it, and a callback that must run at the deadline is an alarm in
interrupt context, which @secref["guide-rtos-m4"] shows for the AUTOSAR
API.

@itemize[
 @item{@bold{What a reader should take away.} A software timer is a
  deadline plus a callback, and both halves already existed: the deadline
  is a sleeping task's deadline, the callback is a task woken by a
  semaphore. What the file adds is the queue between them.}
 @item{@bold{Stopping a timer.} @racket[k_timer_stop] removes a running
  timer from the list. A callback that was already handed to the timer
  task is not run: the expired entry is dropped. The same is true for a
  timer restarted before its callback ran.}
]

@section[#:tag "ref-rtos"]{RTOS API}

@defproc[(k_task_create [name string?] [prio byte?] [entry procedure?]
[arg any/c] [stack vector?] [stack_words exact-nonnegative-integer?])
task?]{Creates a task on a caller-provided stack. Priority 0 is the highest.}

@defproc[(k_start) void?]{Starts the scheduler and never returns.}

@defproc[(k_yield) void?]{Moves the current task to the tail of its priority
level and switches.}

@defproc[(k_sleep [ticks exact-nonnegative-integer?]) void?]{Blocks for the
given number of kernel ticks.}

@defproc[(k_ticks) uint32?]{Tick counter since boot, counted in whole
ticks while the idle task sleeps with the tick stopped.}

@defproc[(k_idle_stats [sleeps (box/c exact-nonnegative-integer?)]
[ticks_asleep (box/c exact-nonnegative-integer?)]) void?]{Writes how many
times the idle task stopped the tick and how many ticks passed while it
was stopped. The difference across a sleep shows what the sleep cost:
see @secref["guide-rtos-m5"].}

@subsection{Software timers}

A timer is a deadline with a callback. The callback runs in the timer
task, one at a time in the order of expiry; see @secref["guide-rtos-m6"].

@defproc[(k_timer_init [t k_timer?] [fn procedure?] [arg any/c]) void?]{Initialises
a timer that calls @racket[fn](@racket[arg]). The timer is not running.}

@defproc[(k_timer_start [t k_timer?] [ticks exact-nonnegative-integer?] [period exact-nonnegative-integer?]) void?]{Arms
the timer to fire @racket[ticks] from now (0 fires at the next tick) and
to repeat every @racket[period] ticks afterwards; a period of 0 makes it
a one-shot. Starting a running timer restarts it. Safe from tasks and
interrupt handlers.}

@defproc[(k_timer_stop [t k_timer?]) void?]{Stops the timer; a callback
already queued is not run.}

@defproc[(k_timer_running [t k_timer?]) boolean?]{True while the timer is armed.}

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
@filepath{rtos/compat/freertos/FreeRTOS.h}. Every function below is a direct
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

@section[#:tag "ref-autosar"]{AUTOSAR OS compatibility}

The names and return codes follow ISO 17356-3; the types are the ones
defined in @filepath{rtos/compat/autosar/Os.h} and
@filepath{rtos/compat/autosar/Std_Types.h}. Every service returns a
@racket[StatusType]: @racket[E_OK] or one of the standard's
@racket[E_OS_*] codes. See @secref["guide-rtos-m4"] for the mapping.

@subsection{Configuration}

The configuration block is written in the application, in the order the
generator would emit it: the object lists, then the object definitions,
then the tables.

@defform[(OS_TASK_DEF name prio extended? autostart?)]{Declares the
control block, the stack and the body of a task. Lower @racket[prio] is
higher priority, as in the kernel and as in the standard.}

@defform[(TASK name body ...)]{Defines the body of a task declared with @racket[OS_TASK_DEF]. The body must end in
@racket[TerminateTask] or @racket[ChainTask]; returning from it
suspends the task.}

@defform[(OS_DEFINE_TASKS list)]{Defines the task table from a list of
task names. @racket[OS_TASK(name)] is the @racket[TaskType] of a task.}

@defform[(OS_DEFINE_RESOURCES list)]{Defines the resource table from a
list whose entries are @racket[(name ceiling)]. @racket[OS_RESOURCE(name)] is
its @racket[ResourceType].}

@defform[(OS_ALARM_ACTIVATE_TASK name task start cycle mode)]{Defines
an alarm that activates @racket[task]. A @racket[mode] other than 0
autostarts it in that application mode. @racket[OS_ALARM_SET_EVENT] and
@racket[OS_ALARM_CALLBACK] define the other two kinds.}

@defform[(OS_DEFINE_ALARMS list)]{Defines the alarm table.}

@defform[(OS_DEFINE_SPINLOCKS list)]{Defines the spinlock table from a
list whose entries are @racket[(name order)].}

@defform[(ISR name body ...)]{Defines a category 2 interrupt handler.}

@defform[(OS_DEFINE_ISRS list)]{Binds handlers to interrupt lines from
a list whose entries are @racket[(name irq)].}

@defform[(OS_TICKS ms)]{The number of ticks in @racket[ms] milliseconds;
a constant expression.}

@subsection{Tasks and events}

@defproc[(ActivateTask [t task?]) status?]{Moves a suspended task to
ready. A task that is not suspended yields @racket[E_OS_LIMIT].}

@defproc[(TerminateTask) status?]{Ends the calling task's activation.}

@defproc[(ChainTask [t task?]) status?]{Activates @racket[t] and
terminates the caller.}

@defproc[(Schedule) status?]{Yields the processor to a ready task of
equal priority.}

@defproc[(GetTaskID [t (or/c #f (box task?))]) status?]{Writes the
calling task into @racket[t], or false outside any task.}

@defproc[(GetTaskState [t task?] [state (box task-state?)]) status?]{Writes
the state of @racket[t]. @racket[task-state?] is one of
@racket[SUSPENDED], @racket[READY], @racket[RUNNING] and
@racket[WAITING].}

@defproc[(SetEvent [t task?] [mask exact-positive-integer?]) status?]{Sets
bits in an extended task's event mask. From an ISR this is the call
to use.}

@defproc[(WaitEvent [mask exact-positive-integer?]) status?]{Blocks
until any bit of @racket[mask] is set. The bits stay set. The caller
must be an extended task holding no resource or spinlock.}

@defproc[(GetEvent [t task?] [mask (box exact-nonnegative-integer?)]) status?]{Reads
the event mask.}

@defproc[(ClearEvent [mask exact-positive-integer?]) status?]{Clears
bits of the caller's event mask.}

@subsection{Resources, spinlocks, interrupts}

@defproc[(GetResource [r resource?]) status?]{Takes a resource. The
holder runs at the priority the kernel's inheritance gives it.}

@defproc[(ReleaseResource [r resource?]) status?]{Releases the most
recently taken resource.}

@defproc[(GetSpinlock [s spinlock?]) status?]{Takes a spinlock in
rising @racket[order].}

@defproc[(TryToGetSpinlock [s spinlock?] [success (box spinlock-result?)]) status?]{Takes
a spinlock without failing; @racket[success] says whether it was taken.}

@defproc[(ReleaseSpinlock [s spinlock?]) status?]{Releases the most
recently taken spinlock.}

@defproc[(DisableAllInterrupts) void?]
@defproc[(EnableAllInterrupts) void?]
@defproc[(SuspendAllInterrupts) void?]
@defproc[(ResumeAllInterrupts) void?]
@defproc[(SuspendOSInterrupts) void?]
@defproc[(ResumeOSInterrupts) void?]{Mask and restore. The
@racketid{Suspend}/@racketid{Resume} pairs nest.}

@subsection{Counters, alarms, start}

@defproc[(SetRelAlarm [a alarm?] [increment exact-nonnegative-integer?]
[cycle exact-nonnegative-integer?]) status?]{Arms @racket[a] to expire
in @racket[increment] ticks and every @racket[cycle] ticks after that
(0: once).}

@defproc[(SetAbsAlarm [a alarm?] [start exact-nonnegative-integer?]
[cycle exact-nonnegative-integer?]) status?]{Arms @racket[a] at an
absolute tick.}

@defproc[(CancelAlarm [a alarm?]) status?]{Disarms an armed alarm.}

@defproc[(GetAlarm [a alarm?] [ticks (box exact-nonnegative-integer?)]) status?]{Ticks
until the next expiry.}

@defproc[(GetCounterValue [c counter?] [value (box exact-nonnegative-integer?)]) status?]{Reads
the tick counter.}

@defproc[(GetElapsedValue [c counter?] [value (box exact-nonnegative-integer?)]
[elapsed (box exact-nonnegative-integer?)]) status?]{Ticks since
@racket[value] was read, and reads it again.}

@defproc[(StartOS [mode app-mode?]) void?]{Calls @racket[StartupHook],
binds the ISR table, starts the autostarted alarms and tasks and
starts the scheduler. Never returns.}

@defproc[(ShutdownOS [error status?]) void?]{Calls @racket[ShutdownHook]
and stops with interrupts masked.}

@defproc[(GetActiveApplicationMode) app-mode?]{The mode passed to
@racket[StartOS].}
