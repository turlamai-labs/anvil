#lang scribble/manual

;; HAL reference shared by both track manuals: each includes it as the
;; first reference chapter, before its own kernel.

@title[#:tag "ref-hal"]{HAL}

@defproc[(hal_console_putc [c char?]) void?]{Writes one character to the
console.}

@defproc[(hal_critical_enter) boolean?]{Masks interrupts and returns whether
they were enabled before.}

@defproc[(hal_critical_exit [prev boolean?]) void?]{Restores the interrupt
mask saved by @racket[hal_critical_enter].}

@defproc[(hal_context_switch) void?]{Pends a context switch.}

@defproc[(hal_in_isr) boolean?]{True inside an interrupt handler. Blocking
calls check this and panic.}

@defproc[(hal_irq_init) void?]{Brings the interrupt controller up and
binds the tick line. On Cortex-M it sets the priority of the switch and
tick exceptions; on Cortex-A it asks the board for its controller
(@racket[hal_board_irq_init]) and attaches the generic timer's line.
Call once before attaching any line.}

@defproc[(hal_board_irq_init) void?]{Board: initialises the interrupt
controller. Defined by every Cortex-A board (a GICv2 on the boards this
kernel targets); no Cortex-M board defines it. Called from
@racket[hal_irq_init].}

@defproc[(hal_irq_attach [irq exact-nonnegative-integer?] [handler procedure?]) void?]{Routes
an interrupt line to a handler and enables the line. On Cortex-M
@racket[irq] is the NVIC line number; on Cortex-A it is the GIC INTID:
0 to 15 for an SGI, 16 to 31 for a PPI, 32 and up for a shared
peripheral interrupt.}

@defproc[(hal_irq_pend [irq exact-nonnegative-integer?]) void?]{Forces an
interrupt line pending, as a peripheral assertion would. For an SGI
this writes the GIC's software interrupt register.}

@defproc[(hal_millis) uint32?]{Milliseconds since boot.}

@defproc[(hal_tick_sleep [ticks exact-nonnegative-integer?]) boolean?]{Stops
the periodic tick and loads the hardware timer once for @racket[ticks]
ticks, then calls @racket[hal_board_sleep]. Call with interrupts masked,
before @racket[hal_wait_for_interrupt]. Any interrupt may end the sleep
early. Returns @racketid{#f} when a tick was already pending: nothing
was stopped and @racket[hal_tick_wake] then reports nothing. Cortex-M:
the sleep is at most @tt{0xFFFFFF / cycles-per-tick} ticks long; Cortex-A,
at most @tt{2^31 / increments-per-tick} ticks (the generic timer's value
register is 32 bits). A longer request is cut to the limit and the caller
asks again. On Cortex-A the timer line must be edge-triggered
(@racket[hal_gic_set_edge]): the one-shot's interrupt is latched while
interrupts are masked and the timer handler acknowledges it without a
tick, through @racket[arm_a_timer_take_oneshot].}

@defproc[(hal_tick_wake) exact-nonnegative-integer?]{Calls
@racket[hal_board_wake], counts the ticks that passed while the tick was
stopped, advances @racket[hal_millis] by them and restarts the periodic
tick. A fraction of a tick becomes the first, shorter period of the
restarted tick. Call with interrupts masked, after the sleep
instruction, whether or not @racket[hal_tick_sleep] stopped the tick.}

@defproc[(hal_board_sleep) void?]{Board: entered from
@racket[hal_tick_sleep] before the sleep instruction. A board that can go
deeper than that instruction's sleep state (a lower clock, a regulator, a
stop mode with a wake-up timer) does it here. The weak default in
@filepath{hal/power.c} does nothing.}

@defproc[(hal_board_wake) void?]{Board: entered from
@racket[hal_tick_wake] after the sleep instruction; puts back
whatever @racket[hal_board_sleep] changed.}

@defproc[(hal_board_virtio_mmio [index exact-nonnegative-integer?]) exact-nonnegative-integer?]{Board:
the kernel's address of the @racket[index]-th virtio-mmio device on the
board, or 0 when the board has none or @racket[index] is past the last
one. A board with virtio maps the region and answers the device's
registers; a driver asks for each in turn and binds to the devices it
knows (the unix profile's block driver). The weak default in
@filepath{hal/bus.c} answers 0: a board without virtio defines nothing.}

@defproc[(hal_user_enter [entry exact-nonnegative-integer?] [sp exact-nonnegative-integer?] [arg exact-nonnegative-integer?] [exit-code (box/c exact-nonnegative-integer?)]) exact-integer?]{Runs
the program linked at the user address @racket[entry] on the user stack
ending at @racket[sp], with @racket[arg] in its r0. The program's table
must already be in TTBR0 (@racket[hal_mmu_user_switch]). Returns 0 when
the program exited through @racket[HAL_SYS_EXIT], with its code in
@racket[exit-code], and -1 when the HAL stopped it after a fault.}

@defstruct[hal_user_ctx ([r4 exact-nonnegative-integer?] [r5 exact-nonnegative-integer?] [r6 exact-nonnegative-integer?] [r7 exact-nonnegative-integer?] [r8 exact-nonnegative-integer?] [r9 exact-nonnegative-integer?] [r10 exact-nonnegative-integer?] [r11 exact-nonnegative-integer?] [r12 exact-nonnegative-integer?]
 [r0 exact-nonnegative-integer?] [r1 exact-nonnegative-integer?] [r2 exact-nonnegative-integer?] [r3 exact-nonnegative-integer?]
 [sp_usr exact-nonnegative-integer?] [lr_usr exact-nonnegative-integer?] [pc exact-nonnegative-integer?] [cpsr exact-nonnegative-integer?])]{Cortex-A:
the registers of a program as an exception entry saved them, r0 to r12,
the user sp and lr and the pc and cpsr to return to.}

@defproc[(hal_user_ctx_save [ctx hal_user_ctx?]) void?]{Cortex-A:
fills @racket[ctx] from the system call frame the program's latest
@tt{svc} left. Only valid inside a system call.}
@defproc[(hal_user_ctx_restart [ctx hal_user_ctx?]) void?]{Cortex-A:
backs @racket[ctx]'s pc up to the @tt{svc} instruction the program
called with, so that the program resumed from @racket[ctx] makes the
same call again with the same registers (what @racket[k_proc_wake] does
for a call that blocked).}

@defproc[(hal_user_ctx_load [ctx hal_user_ctx?]) void?]{Cortex-A:
restores @racket[ctx] and returns to the program: the way the scheduler
resumes a saved process. Never returns; the program's table must be in TTBR0.}

@defproc[(hal_user_enter_ctx [ctx hal_user_ctx?] [exit-code (box/c exact-nonnegative-integer?)]) exact-integer?]{Cortex-A:
like @racket[hal_user_enter], for a program saved with
@racket[hal_user_ctx_save] instead of one that never ran. Returns
@racket[HAL_USER_EXITED] (0) with the exit code in @racket[exit-code]
when the program exits, @racket[HAL_USER_FAULTED] (-1) after a fault,
and @racket[HAL_USER_SUSPENDED] (1) when the kernel took the CPU away
from the program (@racket[hal_user_resume] from a system call, or
@racket[hal_user_preempt] from the tick interrupt) and its registers are
in the process's context.}

@defproc[(hal_user_resume [outcome exact-integer?] [code exact-nonnegative-integer?]) void?]{Cortex-A:
ends the running program's turn from inside a system call handler or an
interrupt handler: the program does not return there. The kernel
resumes where the @racket[hal_user_enter_ctx] that entered the program
was called, and that call returns @racket[outcome] (@racket[HAL_USER_SUSPENDED]
after the kernel saved the registers, @racket[HAL_USER_EXITED] for exit,
@racket[HAL_USER_FAULTED] for a fault). Never returns.}

@defproc[(hal_user_preempt [saved hal_user_ctx?]) boolean?]{Cortex-A,
called by the HAL from the interrupt entry when the interrupt hit a
program: @racket[saved] holds the program's registers. The kernel
returns true when it keeps them (the process has used its time slice) and
the HAL then returns from the interrupt as from a suspended system call;
false when the program is to go on. Defined in
@filepath{unix/kernel/k_proc.c}; never asked while the kernel is in a
system call, since a call is never interrupted by a switch.}

@defproc[(hal_user_fault [far exact-nonnegative-integer?] [write boolean?]) boolean?]{Cortex-A,
called by the data abort handler for a fault in user mode: @racket[far]
is the address, @racket[write] says whether the faulting access was a
store. The kernel returns true when it changed the running process's
table so that the access can be retried (copy on write:
a shared read-only page is copied, or
made writable when the writer is its only user); false when the
program is at fault and is to be stopped. Defined in
@filepath{unix/kernel/k_proc.c}.}
