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
 @item{@filepath{rtos/kernel/k_task.h}: the task control block. Every
  blocking state is a field here, so read it before anything that blocks.}
 @item{@filepath{rtos/kernel/k_sched.c}: ready lists, the tick and the
  choice of the next task.}
 @item{@filepath{rtos/kernel/k_wait.c}: wait lists and deadlines. This is
  the one mechanism every primitive below is built from; it is kernel
  private and nothing outside @filepath{rtos/kernel} includes it.}
 @item{One primitive per file, shortest first: @filepath{k_sem.c},
  @filepath{k_mutex.c}, @filepath{k_queue.c}, @filepath{k_event.c},
  @filepath{k_pool.c} under @filepath{rtos/kernel/}. Each header states
  the rule the primitive adds on top of @filepath{k_wait.c}.}
 @item{@filepath{rtos/examples/}: one lesson per file, in the order
  @filepath{demos.h} lists them. @filepath{main.c} only starts them.}
 @item{@filepath{rtos/compat/freertos/}: the FreeRTOS names for everything
  above, one header and one source file each. Read it last, or first if
  you already know FreeRTOS.}
 @item{@filepath{rtos/compat/autosar/}: the AUTOSAR OS (ISO 17356-3) names for
  everything above, one concept per file. Read it after FreeRTOS; the
  two together show what a legacy API costs and what it buys.}
]

@subsection{Milestone 1: boot and the first context switch}

@itemize[
 @item{@secref["guide-rtos-m1"] runs a fixed-priority pre-emptive scheduler on
  a Cortex-M4 under QEMU.}
 @item{@secref["guide-unix-m1"] boots a Cortex-A7 and reports uptime from
  the generic counter.}
]

@subsection{Milestone 2: waiting and interrupt handlers}

@itemize[
 @item{@secref["guide-rtos-m2"] adds semaphores, priority-inheriting
  mutexes, queues, event groups, memory pools and interrupt registration
  to the RTOS profile.}
 @item{@secref["guide-unix-m2"] gives the same Cortex-A7 its interrupt
  path: a GICv2, the generic timer as the tick and a software-generated
  interrupt, under the HAL contract the RTOS profile already keeps.}
]

@subsection[#:tag "guide-rtos-m1"]{RTOS: boot and scheduler}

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

@subsection[#:tag "guide-unix-m1"]{Unix: boot on Cortex-A7}

Sources to read, in order:

@itemize[
 @item{@filepath{hal/arm-a/startup.S}: core parking, per-mode stacks, VBAR,
  exception vectors. The vector table is 32-byte aligned because VBAR keeps
  only bits [31:5]; the shared entry stays in the mode the exception was
  taken in and returns with @tt{movs pc, lr}, which reloads CPSR from that
  mode's SPSR.}
 @item{@filepath{hal/arm-a/arm-a.c}: HAL for ARMv7-A and fault reporting.}
 @item{@filepath{unix/boards/virt/board.c}: PL011 console, the GIC's base
  addresses and the generic counter as the time base.}
]

@subsection[#:tag "guide-unix-m2"]{Unix: the interrupt path}

The unix profile runs on QEMU's @tt{virt} machine, not on the
@tt{raspi2b} of milestone 1: the BCM2836 interrupt controller is a
Raspberry Pi design and teaches nothing that transfers, while
@tt{virt} has a GICv2, the ARM generic timer and a PL011, which is the
same set an i.MX6ULL has (its GIC is a GIC-400). The drivers below are
written for the i.MX6ULL and happen to run here first.

Three files, one idea each:

@itemize[
 @item{@filepath{hal/gicv2.h}: what a GIC is. SGIs (0 to 15), PPIs (16
  to 31) and SPIs (32 and up); the distributor, which every core shares
  and which routes a line to a core; the CPU interface, which a core
  talks to: acknowledge (IAR), then end of interrupt (EOIR).}
 @item{@filepath{hal/arm-a/gicv2.c}: the register map. Everything is
  routed to core 0 at one of two priorities, every line has a handler in
  a table, and @racket[hal_gic_pend] turns an SGI into a register write
  and an SPI into a pending bit.}
 @item{@filepath{hal/arm-a/gtimer.c}: the ARM generic timer. A 64-bit
  counter at a fixed frequency (CNTFRQ, 62.5 MHz here) and a comparator
  written with a relative value; the handler re-arms it, so the period
  is the same every time.}
]

The contract is the one the RTOS profile already keeps on Cortex-M:
the board starts the tick source in @racket[hal_board_init],
@racket[hal_irq_init] binds the tick line to the HAL's time base, and
the kernel implements @racket[hal_tick_isr]. On Cortex-M the line is
SysTick and the controller is the CPU; on Cortex-A the line is PPI 27
and the controller is a board device, which is why
@racket[hal_board_irq_init] exists only on this side.

@filepath{unix/examples/main.c} is the whole demo: count ticks in
@racket[hal_tick_isr], attach a handler to SGI 0, sleep in
@racket[hal_wait_for_interrupt] and pend the SGI from thread mode.
The SGI path is the one a core uses to poke another core; with one core
running, it pokes itself.

Two things this port does not do, both deliberate. Handlers run in IRQ
mode on the IRQ stack, with the CPU's IRQ line masked for the whole
handler: no nested interrupts, so no priority pre-emption of handlers
either. And the GIC's own state is never saved across a context switch,
because there are no kernel threads to switch to yet; milestone 4 adds
them, and with them the question of what a handler may block on.

@subsection[#:tag "guide-unix-m3"]{Unix: translation}

Milestone 3 turns on the MMU. Until now every address the kernel used
was a physical address; from here a pointer is a virtual address the
MMU translates through a table the kernel wrote, and what is not in
the table does not exist for the CPU.

Read, in order:

@itemize[
 @item{@filepath{hal/mmu.h}: the contract. The board lists what exists
  in physical memory and of which kind (RAM or device), and the HAL maps
  each region, returning the kernel's address of it. A table that maps
  every address to itself is the first table every kernel builds: it
  changes nothing about the addresses the kernel already uses, so the
  code that enabled the MMU keeps running.}
 @item{@filepath{hal/arm-a/startup.S}: the bootstrap, in
  @tt{.text.boot}, which runs with the MMU off and is the only code in
  the kernel that uses physical addresses. It zeroes @tt{.bss}, fills
  the first entries of the HAL's table, installs the table, drains (a
  @tt{dsb}), flushes the TLB and the branch predictor, sets the three
  SCTLR bits (MMU, data cache, instruction cache), executes an
  @tt{isb} and jumps. The instruction after the @tt{isb} is the first
  one fetched through the table, so the section it is running in must
  already be mapped.}
 @item{@filepath{hal/arm-a/mmu.c}: one level-1 table in the
  short-descriptor format of ARMv7-A, 4096 entries of one 1 MB section
  each. Bits 31 to 20 of a virtual address select the entry for the
  kernel; the entry holds the physical section and its attributes:
  cacheable for RAM, never cached and never executed for devices (a
  peripheral register read twice means something different from a RAM
  byte read twice), and nothing at all for everything else, which is a
  fault.}
 @item{@filepath{hal/arm-a/arm-a.c}: the abort handlers read the fault
  address register (DFAR or IFAR) and the fault status (DFSR or IFSR), so
  a wild pointer becomes a line with the address in it instead of a
  silent write into some peripheral.}
]

@filepath{unix/boards/virt/board.c} describes its memory in three calls,
before it touches a single register, and every register access from then
on goes through the address the mapping returned.

What this milestone does not do, and milestone 4 does: split the address
space between kernel and user, and give the CPU a less privileged mode
to run programs in (ADR 0004).

@subsection[#:tag "guide-unix-m4"]{Unix: user mode}

Milestone 4 moves the kernel into the top half of the address space and
runs a program in the bottom half with less privilege than the kernel.
The MMU does the separation; the CPU mode does the enforcement; the
@tt{svc} instruction is the only door between them.

@subsubsection{One table, two windows}

With @tt{TTBCR.N = 1} the architecture looks at bit 31 of every address
before it walks a table: zero means TTBR0, one means TTBR1. Both
registers point at the same 16 KB table, and the same table serves two
different indexings:

@tabular[#:sep @hspace[2]
         #:column-properties '(left left left left)
         #:row-properties '(((#:alignment left)))]{
 @list[
  @list[@elem{@bold{Addresses}} @elem{@bold{Register}} @elem{@bold{Index}}
        @elem{@bold{Used by}}]
  @list[@elem{0x00000000 to 0x7FFFFFFF} @elem{TTBR0} @elem{bits 30 to 20, 2048 entries}
        @elem{the user program; the bootstrap's own section}]
  @list[@elem{0x80000000 to 0xFFFFFFFF} @elem{TTBR1} @elem{bits 31 to 20, 4096 entries}
        @elem{the kernel}]
 ]
}

The kernel's address of anything in RAM is its physical address with bit
31 set (@tt{KVA_OFFSET}, one constant in the linker script, in
@tt{startup.S} and in @tt{mmu.c}). The kernel is linked at
@tt{0xc0081000} and loaded at @tt{0x40081000}; the bootstrap writes
the entry for both addresses of its own section, switches the MMU on
and jumps to the link address, and from then on nothing in the kernel
is a physical address any more.

Because TTBR0 is the only thing that changes between programs, the
kernel never appears in a user table, and the two halves do not need
to be copied: @racket[hal_mmu_user_switch] writes one register and
flushes the TLB.

@subsubsection{The two modes}

@itemize[
 @item{@bold{The kernel} runs in SVC mode. Its sections are mapped
  @tt{AP = 01}, privileged only: a read from user mode is a fault with
  the address in it, which is the whole point.}
 @item{@bold{The program} runs in user mode. Its section is mapped
  @tt{AP = 11}, and nothing else exists in its table, so it can reach its
  code, its data and its stack and nothing else. It is linked at
  @tt{0x00100000} and loaded at @tt{0x40100000}, on a 1 MB boundary, so
  one section maps it.}
]

@racket[hal_user_enter] is the door in. It saves where the kernel is,
writes the program's table into TTBR0, switches to SYS mode to set the
user stack pointer, switches back to SVC mode, loads SPSR with user
mode, and returns to it with @tt{movs pc, lr}: that form of return
copies SPSR into CPSR, which is how the CPU enters the less privileged
mode. The kernel resumes at the label after the asm, and
@racket[hal_user_resume] is the door out: it restores the kernel's
table, stack and mode and jumps there, from either the SVC handler
(the program asked to exit) or an abort handler (the program faulted).

@subsubsection{System calls}

The program traps with @tt{svc #0} (@racket[hal_user_syscall] in
@filepath{hal/user.h}, the one CPU instruction outside
@filepath{hal/arm-a/}, and in a header because the trap has to sit in
the program's own code). The vector saves the user's registers in a
frame and calls @racket[hal_svc_entry] with the frame; the kernel's
@racket[hal_user_syscall_handler] answers with the frame's r0 to r3 and
its result becomes the user's r0 on return. Number 0 is exit and is
the HAL's own: the program does not continue after it.

The kernel never trusts a user pointer: @racket[SYS_WRITE] copies the
bytes into a kernel buffer, bounded to the length given, before it
prints anything.

@subsubsection{What the lesson shows}

@filepath{unix/examples/user_hello.c} runs twice. With argument 0 it
also reads the kernel's text; that read is a section permission fault
with the address in it, the HAL stops the program, and the kernel
continues at the next line. With argument 1 it exits through the system
call, and the kernel prints the exit code. A fault in a program is a
line of output, not a dead kernel.

What this milestone does not do, and milestone 6 will: run more than one
program, load a program from a file, and map anything finer than 1 MB.

@subsection[#:tag "guide-unix-m5"]{Unix: kernel threads}

A kernel thread is a function with a stack of its own. The scheduler in
@filepath{unix/kernel/k_thread.c} is a short file on purpose: an array of
threads, an index into it, and a round-robin walk to the next runnable
one. Read it with these three facts in mind.

@itemize[
 @item{@bold{A switch is a stack swap.} Everything a thread owns lives on
 its stack or in the callee-saved registers r4 to r11. @racket[hal_ctx_switch]
 pushes those nine words, stores the stack pointer into the slot of the
 thread leaving, loads the slot of the thread arriving and pops the same
 nine words. Nothing else distinguishes one thread from another.}
 @item{@bold{A new thread starts from a frame the kernel wrote.}
 @racket[hal_ctx_make] writes the nine words below the top of the new
 stack: the entry in r4, the argument in r5, and the trampoline
 @racket[hal_ctx_start] where the return address goes. The first switch to
 the thread ``returns'' into the trampoline, which moves the argument to
 r0 and jumps to the entry. The thread begins in the middle of a
 @racket[hal_ctx_switch] it never entered, which is exactly what a
 switched-out thread sees when it resumes.}
 @item{@bold{The swap is assembly.} After the stack pointer changes, a C
 function would restore the registers the compiler saved @emph{on the way
 in} from the @emph{other} thread's stack. @racket[hal_ctx_switch] in
 @filepath{hal/arm-a/context.S} touches no memory except the two stacks,
 and the C scheduler around it masks interrupts so a timer tick never
 catches the kernel between the two stacks.}
]

The scheduling policy is cooperative: a thread runs until it calls
@racket[k_thread_yield] or @racket[k_thread_exit], and the order in the
lesson is the order of creation because nothing else can intervene. A
thread function that @emph{return}s is a bug, and @racket[hal_ctx_returned]
says so: a thread must end with @racket[k_thread_exit], which marks it
unrunnable and switches away for good.

@margin-note{The RTOS profile pre-empts, and the unix profile's processes
do since milestone 8 (@secref["guide-unix-m8"]); kernel threads do not.
Pre-emption adds a timer-driven yield and per-thread interrupt masks; it
changes who calls @racket[k_thread_yield], not the swap.}

@filepath{unix/examples/main.c} creates four threads: three that print a
round number and yield, and one that runs the user program of the
previous chapter twice. The user program runs on the thread's stack: a
system call enters the kernel in SVC mode on that stack, and returns to
the same thread. After the last thread exits, @racket[k_thread_start]
returns to its caller, which is thread 0 and never switched.

@subsection[#:tag "guide-unix-m6"]{Unix: loading an ELF}

From here on a program is a file. @filepath{unix/examples/user_hello.c}
is no longer linked into the kernel image: the build tool compiles it on
its own and links it with @filepath{unix/boards/virt/user.ld}, which places
text, rodata, data and bss at the user address the program expects. The
kernel cannot read a disk yet, so the build tool hands the ELF to the
kernel as a C byte array (@tt{g_user_hello}) that it compiles against:
the kernel knows the program only as bytes, which is exactly what a file
system will hand it later.

@filepath{unix/kernel/k_elf.c} reads those bytes. It defines the two
structures it needs from the ELF format (the file header and one program
header, 32-bit little-endian), checks that the file says of itself what
the kernel relies on (an executable for ARM, every segment inside the
file), and hands each loadable segment to a callback. The loader does
not know about page tables; the caller in @filepath{unix/kernel/k_proc.c}
maps a page per page of the segment (@racket[load_segment]); at this
milestone a whole section), copies the file
bytes through the kernel's mapping of those pages, and zeroes the rest
of the segment, which is the program's @tt{.bss}.

Three numbers on the line the lesson prints tell the story: one segment,
284 bytes of file, entry @racket[0x100000]. Everything the program has
is in those bytes; its stack is a section the kernel maps and never
writes; the rest of its section is zero. The program is loaded once per
process (@secref["guide-unix-proc"] runs it twice), so its @tt{.data}
starts fresh each time: both runs report 4662, where the linked-in copy
of milestone 4 reported 4661 and then 4662 on a variable it had already
incremented.

@subsection[#:tag "guide-unix-proc"]{Unix: processes}

A process is a program plus an address space of its own.
@filepath{unix/kernel/k_proc.c} keeps at most eight of them in a static
array: a name, a state (@tt{FREE}, @tt{RUNNING}, @tt{BLOCKED} or
@tt{ZOMBIE}), the parent's id, the child a blocked process waits for,
the entry and stack the program starts with, the exit code, a saved
user context and a level-1 page table of 16 KB. The pages that back
the table come from a fixed arena of physical memory
(@racket[0x41000000] to @racket[0x43000000]), handed out by
@filepath{unix/kernel/k_page.c} (@secref["guide-unix-cow"]).

@racket[k_proc_spawn] loads the file's ELF into a fresh table and
@racket[k_proc_run] enters the program from the registers the spawn
wrote for it, with @racket[hal_user_enter_ctx]. What makes it a
process rather than a program is what happens on the way out:

@itemize[
 @item{@bold{exit} is the HAL's @racket[HAL_SYS_EXIT] system call: the
 SVC handler abandons the program and the kernel resumes where
 @racket[hal_user_enter_ctx] left off, with the code. The process becomes a
 zombie until its parent waits for it.}
 @item{@bold{fork} is the kernel's system call @racket[K_SYS_FORK]. The
 child maps the parent's sections, the same physical memory, and both
 tables mark them read-only in user mode (copy on write,
 @secref["guide-unix-cow"]); the kernel copies the parent's saved
 registers into the child and sets the child's r0 to 0. The child is
 @tt{RUNNING} and runs at its turn. The parent's fork returns the
 child's id at once.}
 @item{@bold{wait} is @racket[K_SYS_WAIT]: the parent asks for a child's
 exit code. A child that has already exited is a zombie, and the code is
 handed over at once, the slot freed; a child that still runs makes the
 parent @tt{BLOCKED} until the child's exit wakes it.}
]

Who runs when is @secref["guide-unix-m8"].

The user context is the one new HAL idea. @racket[hal_user_ctx_save]
copies the registers the SVC entry pushed (all of them, r0 to r12 and
the user's sp and lr, which the entry frame now holds) into a
@racket[hal_user_ctx]; @racket[hal_user_ctx_load] writes them back and
returns to user mode; @racket[hal_user_enter_ctx] is the kernel's door
back into a program that was saved mid-way, the way @racket[hal_user_enter]
is the door into one that has never run. The program it returns from
has had every register, so the kernel code at the resume point tells
the compiler so (an empty @tt{asm} with every register clobbered): the
faults this avoids are subtle, see docs/HISTORY.md.

The lesson runs @filepath{unix/examples/user_hello.c} four times
(@secref["guide-unix-m8"] has the last two). The first process
(argument 0) reads a kernel address and is stopped by the kernel: a
fault in one process ends that process and nothing else. The second
forks. The child writes, adds 100 to the program's variable (4761) and
exits with 7; the parent, back from fork, still sees its own copy
(4661), waits for the child and exits with its code. The two numbers,
4661 and 4761, are the address space copy: the child's write went to
a section of its own, made at the write (@secref["guide-unix-cow"]).

@subsection[#:tag "guide-unix-cow"]{Unix: pages and copy on write}

Fork used to copy every section of the parent: 1 MB per section, most
of it never written by either side. Milestone 8 makes the copy lazy
and small, and the MMU does the bookkeeping: a page that two processes
share is mapped read-only in both, and a write to it is a fault the
kernel can answer.

@bold{Pages.} A user table does not use sections. Each of its level-1
entries points at a @bold{level-2 table} (@filepath{hal/arm-a/mmu.c}),
1 KB of 256 entries, each one small page of 4 KB: the walker takes
bits [19:12] of the address as the index into that table. The level-2
tables come from a pool the HAL keeps, 32 of them, one taken for each
megabyte a table maps and given back when the table is cleared
(@racket[hal_mmu_user_table_clear]). The pages the entries point at
come from @filepath{unix/kernel/k_page.c}: the same arena of physical
memory as before (@racket[0x41000000] to @racket[0x43000000]), now in
8192 pages, one bit per page saying allocated and one byte per page
counting the tables that map it. The loader maps a page per page of a
segment (@racket[load_segment]), and the stack is 16 pages.

@bold{fork} (@filepath{unix/kernel/k_proc.c}) walks the parent's table
with @racket[hal_mmu_user_next_page], maps every page at the same user
address into the child with the same physical address
(@racket[hal_mmu_user_map]), and then marks the entry read-only in both
tables (@racket[hal_mmu_user_protect]): the child's always, the
parent's only if it was writable, since a page already read-only is
shared with someone else and only needs one more count
(@racket[k_page_share]). Then @racket[hal_mmu_tlb_flush], because the
parent's table is the one the CPU is using and the walker may have
cached the old permission.

@bold{The fault.} The permission is ``user read-only, privileged
write'' (AP full with APX, @filepath{hal/arm-a/mmu.c}), so the kernel
still writes the page through its own table and only a program's
store faults: a data abort with the write bit set. The abort handler
(@racket[abort_fault]) asks the kernel first, with a hook like the
preemption one: @racket[hal_user_fault(far, write)]. The kernel
(@filepath{unix/kernel/k_proc.c}) looks up the page for the faulting
address in the running process's table (@racket[hal_mmu_user_page]);
if it maps a page of the arena read-only and more than one table maps
it (@racket[k_page_refs]), it allocates a page, copies the 4 KB through
the kernel's addresses, maps the new page writable at that address in
the faulting table, takes one off the count
(@racket[k_page_release]), flushes the TLB and returns true. The
handler then simply returns from the abort, and the CPU retries the
store, which now goes to the process's own copy. If the count is one,
the other side copied first and let the shared page go: the page is
the writer's own, and the entry is made writable where it is, with no
copy at all. Any other fault (an address the table does not map, the
kernel's half, a read) is the program's, and it is stopped as before.

@bold{Letting go.} When a process exits or execs,
@racket[table_release] gives every page back through
@racket[k_page_release], which decrements the count and frees the page
only when the last table lets it go, and then empties the table.

The lesson's fork shows all three paths, in the kernel's lines. The
parent, back from fork, pushes onto its stack and faults first:
@tt{proc 1: copy on write at 0x20f000}, the one stack page the push
touches, copied for the parent, the count of the shared page now 1.
The child runs, and its own stack push faults with the count at 1: its
entry is made writable, no line. Then the child adds 100 to its
variable in the data page, which the parent never wrote: @tt{proc 2:
copy on write at 0x100000}. The text pages, which nobody writes, are
never copied, and neither are the parent's data page nor the fifteen
stack pages neither side has touched yet: the copy is one page, and
only the page written.

@subsection[#:tag "guide-unix-m7"]{Unix: files}

Until now a program could only talk to the kernel through two calls made
for the lesson. Milestone 7 gives it what a Unix program expects: files.
A program opens @tt{/dev/console}, writes to the descriptor, reads,
closes; it is started from @tt{/bin/user_hello}, a file; and it can
@tt{exec} a file to become another program. Each idea is one file, and
the files depend on each other in one direction:

@itemize[
 @item{@filepath{unix/kernel/k_dev.c}: a @bold{character device} is a
 name and two functions, read and write, between a kernel buffer and
 the device. @filepath{k_console.c} is the first driver: the HAL's UART
 as @tt{/dev/console}. A write to it is the plain bytes, no prefix: the
 kernel's own @racket[k_printf] and the program's output share the port
 without knowing of each other.}
 @item{@filepath{unix/kernel/k_vfs.c}: the @bold{virtual file system}
 turns a path into a vnode, one of a few kinds of thing (a device, a
 file, a directory), through a mount table keyed by the first component
 of the path; the rest of the path belongs to the file system, which
 resolves it one component at a time (@secref["guide-unix-dir"]).
 @tt{/dev} is the device table; @tt{/bin} is a ROM file system.}
 @item{@filepath{unix/kernel/k_romfs.c}: the @bold{ROM file system} reads
 an image the build tool made: each program's ELF as a record of name
 and bytes, and a directory as a record whose bytes are records. The
 image is what a disk will hold; the kernel reads it in place.}
 @item{@filepath{unix/kernel/k_file.c}: an @bold{open file} is a vnode
 and a position, shared by every descriptor that refers to it. Each
 process has four descriptors; fork copies the table, so parent and
 child share the open files (and the position); exit closes them.}
 @item{@filepath{unix/kernel/k_user.c}: the copies between a user
 address and a kernel buffer. Every byte that crosses a system call goes
 through here, bounded by the kernel.}
]

With files, @bold{exec} becomes possible and the process table stops
needing the program's bytes: @racket[k_proc_spawn] takes a path, and
@racket[k_proc_exec] replaces the running process's program. exec
checks the new file (@racket[k_elf_check]) before it gives up the old
image, so a failed exec returns -1 and the program goes on; a
successful one releases the old sections, maps the new image, writes
the registers a fresh program starts with (the same @racket[ctx_start]
spawn uses), and hands the process back to the scheduler
(@racket[hal_user_resume] with @racket[HAL_USER_SUSPENDED]), which runs
the new program at the process's next turn.
Its open files stay open: that is why the exec'd image in the lesson
writes through descriptor 0, which the previous image opened.

The allocator grew up as well: the memory a process maps is given
back when a process exits (its parent reaps it) or execs. Before, a
process that exited left its sections behind; now the lesson runs
three processes in a row out of the same slot and the same memory.

The lesson runs @filepath{unix/examples/user_hello.c} three times from
@tt{/bin/user_hello}. The first (argument 0) faults as before. The
second (argument 1) forks as before, writing through a descriptor this
time. The third (argument 2) execs @tt{/bin/user_hello} with argument 3
and ends as that image: it writes @tt{hello from the exec'd image},
reports 4242 and exits with 5. The process id never changed, and the
kernel's line says so: @tt{proc 1 (user_hello): exec ... from
/bin/user_hello}.

@subsection[#:tag "guide-unix-m8"]{Unix: scheduling}

Until milestone 8 a process ran until it called the kernel, fork ran
the child to its exit inside the parent's fork, and a program that never
called the kernel ran forever. Milestone 8 gives the unix profile the
one thing that makes it feel like a Unix: the kernel decides who runs.
Everything is in @filepath{unix/kernel/k_proc.c}, in three parts.

@bold{The loop.} @racket[k_proc_run] is the scheduler. It picks the next
@tt{RUNNING} process after the one that ran last, round robin over the
table (@racket[pick_next]; the one that ran last is the last candidate,
so a single process always runs), switches to its table, and enters it
with @racket[hal_user_enter_ctx]. That call returns when the process
that ran stops being the one that runs, and the value says why:

@itemize[
 @item{@racket[HAL_USER_EXITED]: the program called exit. The process is a
 zombie, its files are closed, and a parent blocked in @tt{wait} for it
 becomes @tt{RUNNING} with the exit code already in its saved r0, which
 is what @tt{wait} returns there.}
 @item{@racket[HAL_USER_FAULTED]: the same, with the fault flag.}
 @item{@racket[HAL_USER_SUSPENDED]: the program did not end; the kernel
 took the CPU away and has the program's registers in the process's
 context. The loop just picks the next process.}
]

The loop returns when no process is @tt{RUNNING}: every one has exited,
or blocks for a child that will never exit (a deadlock, which the kernel
does not detect; the lesson has none). A parent that exits before its
children does not stop them: @racket[k_proc_run] runs the whole family.

@bold{Giving up the CPU.} Two system calls end a process's turn without
ending the process, both through the same @racket[suspend_current]:
save the registers from the SVC frame into the process's context and
call @racket[hal_user_resume] with @racket[HAL_USER_SUSPENDED], which
goes back to the @racket[hal_user_enter_ctx] call that entered the
program, as if the program had exited, but with the outcome saying
``not finished''.

@itemize[
 @item{@racket[K_SYS_YIELD] (15): the program says ``my turn is over''.
 The process stays @tt{RUNNING} and gets the CPU again when its turn
 comes round.}
 @item{@racket[K_SYS_WAIT] for a child that is still @tt{RUNNING}: the
 process is @tt{BLOCKED} and @racket[waiting] names the child. Only the
 child's exit wakes it (see the loop above); a @tt{wait} for a child
 that has exited returns at once.}
]

@bold{Taking the CPU away.} The tick interrupt calls
@racket[k_proc_tick], which counts the running process's slice and the
ticks since boot (@racket[k_proc_ticks], also a system call,
@racket[K_SYS_TICKS] (14), so a program can measure time). The IRQ
entry (@racket[hal_irq_entry]) keeps the full frame of the interrupted
program, and when the interrupt hit user mode it hands the frame to the
kernel: @racket[hal_user_preempt] says yes when the process is
@tt{RUNNING} and has run for @racket[K_PROC_QUOTA_TICKS] ticks (two,
200 ms), keeps the registers in the process's context, and the HAL
returns from the interrupt the way it returns from a system call that
suspended the program: @racket[hal_user_resume] with
@racket[HAL_USER_SUSPENDED], which lands in the scheduler's loop, which
picks another process. The kernel's line @tt{proc N (name) preempted at
tick T} is written there.

Two things keep this simple, and both are deliberate. A preemption
happens only when the interrupt hits @italic{user mode}: in a system
call the CPU is already in the kernel, and the kernel does not switch
processes in the middle of a call, so kernel data needs no locks yet
(@racket[hal_user_preempt] is never asked then). And the quota is two
ticks: one tick is 100 ms, and the lesson's programs are faster than
that except the one that spins on purpose.

The lesson's third and fourth runs show both halves. The third
(argument 1, the fork) now interleaves: the parent writes
@tt{hello from the parent} and yields, the child writes @tt{hello from
the child} and yields, the parent writes again and calls @tt{wait} for
a child that still runs, so it blocks; the child, the only
@tt{RUNNING} process, writes @tt{hello from the child again} and exits
with 7; the parent wakes, its @tt{wait} returns 7, it writes
@tt{hello again from the parent} and exits with 7. The fourth
(argument 4) never calls @tt{yield}: it asks for the tick count and
spins for ten ticks, and the kernel's @tt{preempted at tick} lines
appear every two ticks until it reports 4444 and exits. Between the
preemptions there is nothing else to run, so the loop picks the same
process again at once; the lines show the kernel taking the CPU and
giving it back, which is what a scheduler does when it is the only
candidate.

@margin-note{The RTOS profile has had a priority pre-emptive scheduler
since milestone 1; the unix profile now has round-robin with time
slices, the way a time-sharing system does. Priorities, sleep and
timers that wake processes are not here yet: docs/ROADMAP.md.}

@subsection[#:tag "guide-unix-dir"]{Unix: directories}

A path with two components (@tt{/bin/user_hello}) had one component too
many in it for a Unix: the mount point was the file system, and the
name the entry. Milestone 8 (2) makes the rest of the path the file
system's business, and a directory a thing a program can read.

@bold{A directory is a list of names.} In the ROM image
(@filepath{unix/kernel/k_romfs.h}) a record is now a file (@tt{'R'}) or
a directory (@tt{'D'}); a directory's bytes are a record stream of its
own, its entries, ending with the zero record like the image itself.
So @tt{/bin} is the image, @tt{/bin/etc} is the record @tt{etc} whose
bytes are a stream, and @tt{/bin/etc/motd} is the record @tt{motd} in
that stream. Nothing new was needed to hold a directory: it is a file
whose bytes happen to be more records, which is nearly what a Unix
directory is (there, entries are name and inode number; here, the
entry is the file).

@bold{Resolving a path is a walk.} @racket[k_vfs_lookup] still takes the
first component to find the mount (@racket[k_vfs_mount]) and hands the
rest to the file system; now the rest may have slashes in it, and
@racket[components_ok] checks the grammar first: every component 1 to
@racket[K_VFS_NAME_MAX] characters, no empty component, and @tt{"."} and
@tt{".."} are not names (there is no parent pointer to follow; they
come with a writable file system). The ROM file system's lookup
(@racket[romfs_lookup]) then walks: the entry for the first component
in the image's stream, then the entry for the next component in that
entry's stream if it is a directory (a file in the middle of a path is
``no such file''), and so on to the last component, which is the answer.
The device table's lookup (@racket[dev_lookup]) is the same walk with one
step: @tt{/dev} is a directory whose entries are the devices in
registration order (@racket[k_dev_name]), and a name below it is a
device.

@bold{Reading a directory.} A directory vnode (@racket[K_VNODE_DIR])
carries the function that lists it (@racket[readdir] in the vnode,
@racket[k_vfs_readdir] for the caller), because the file system that
answered the vnode is the one that knows its order. A @tt{read} on a
directory (@racket[k_file_read]) returns one name per call, NUL-terminated,
and 0 at the end of the list; the open file's position is the index of
the next entry. A @tt{write} to a directory is -1 like a write to a
file.

The lesson's fifth run (argument 5) lists @tt{/bin} and @tt{/dev}, one
line per name, and reads @tt{/bin/etc/motd}, a file below a directory:
@tt{dir /bin:}, @tt{user_hello}, @tt{etc}, @tt{dir /dev:},
@tt{console}, @tt{motd: hello from a file}, then the read's length
(18) and exit 6. The image was built by the build tool
(@racket[build-romfs]) from a file list in which @tt{etc/motd} names a
file in a directory; the directory record is made from the names.

@margin-note{Not yet: "." and ".." (they need a parent in the vnode, and
a way back up the walk), symlinks, a root directory above the mount
points. Each is a lesson of its own; see docs/HISTORY.md.}

@subsection[#:tag "guide-unix-ramfs"]{Unix: a writable file system}

A ROM image can be read and that is all it can do. Milestone 8 (4)
adds @filepath{unix/kernel/k_ramfs.c}, a file system a program can
write, mounted at @tt{/tmp}: eight files of up to eight pages each, no
directories below the mount point, no unlink, gone at reset. It is
small on purpose; the lesson is in what had to change for a write to
be possible at all, and nothing of it is in the RAM file system.

@itemize[
 @item{@bold{The vnode says how.} A file vnode used to hold its bytes.
 Now it holds two functions, @racket[read] and @racket[write]
 (@racket[k_vfs_read_fn], @racket[k_vfs_write_fn]): the ROM file system
 answers a read with a copy out of the image and has no write; the RAM
 file system keeps each file as an array of page pointers
 (@filepath{unix/kernel/k_page.c}) and fills a page as the write
 reaches it. @filepath{unix/kernel/k_file.c} reads and writes through
 the functions and moves the position by what came back; it does not
 know where the bytes are. A file whose bytes are in one array keeps
 @racket[data] for them; one that keeps them elsewhere sets
 @racket[data] to NULL and the kernel refuses to exec it: a file is
 not a program.}
 @item{@bold{The mount table says whether.} A file system that can
 create files gives @racket[k_vfs_mount] a third function, create;
 @racket[k_vfs_create] hands a path to the mount that owns it. The
 device table and the ROM image give NULL: open for writing there is
 refused, which is what the lesson shows.}
 @item{@bold{open makes.} @racket[k_file_open] takes flags:
 @racket[K_OPEN_CREAT] makes the file when the lookup finds nothing
 and the file system can create it. Without the flag a missing file
 is still -1.}
]

The lesson's sixth run (argument 6) opens @tt{/tmp/hello} with the
flag, writes a line, closes it, opens it again and reads it back:
@tt{tmp: written to /tmp}. Then a write to @tt{/bin/etc/motd} and an
open with the flag on @tt{/bin/none} both come back -1, and the
report packs the three facts: the 16 bytes read back, 10 for the
refused write and 1 for the refused create (1611). Exit 7.

@subsection[#:tag "guide-unix-posix"]{Unix: the POSIX layer}

A Unix program does not call @racket[hal_user_syscall]; it calls
@tt{open}, @tt{read}, @tt{fork}. Milestone 8 (5) gives it those names:
@filepath{unix/compat/posix} is a set of headers (@tt{unistd.h},
@tt{fcntl.h}, @tt{pthread.h}, @tt{sys/mman.h}) in which every function
is a @tt{static inline} wrapper on one system call, with C types around
it. Nothing in the kernel knows the layer exists: the kernel's ABI stays
@racket[hal_user_syscall] and the @racket[K_SYS_*] numbers, the flags
are the kernel's own values (@racket[O_WRONLY] is
@racket[K_OPEN_WRONLY]), and a program that wants the raw calls keeps
them. errno is not there: a call that fails returns -1 and says no
more.

Four of the names needed something new in the kernel, and each is one
small file or one more case:

@itemize[
 @item{@bold{dup} (@racket[k_file_dup]): a second descriptor for the
 same open file description, so the same position. A description
 already counted its descriptors; dup adds one.}
 @item{@bold{pipe} (@filepath{unix/kernel/k_pipe.c}): a ring of 64 bytes
 with a read function and a write function, which makes it a file
 vnode (@secref["guide-unix-ramfs"]) and nothing more: the rest of the
 kernel has no pipe case. @tt{pipe(fds)} gets two descriptors, one
 opened for reading, one for writing. Blocking came with the next
 milestone (@secref["guide-unix-wait"]); here a read on the empty pipe
 returned -1.}
 @item{@bold{sleep} (@racket[K_SYS_SLEEP]): the process is BLOCKED with
 @racket[wake_tick] set, and @racket[k_proc_tick] makes it RUNNING when
 the tick comes round. The scheduler's loop, finding nothing to run,
 waits for an interrupt instead of returning (and lets interrupts in:
 a system call runs with them masked).}
 @item{@bold{mmap} (@racket[K_SYS_MMAP]): @racket[k_proc_space_map] maps
 zeroed pages at the address space's next free address
 (@racket[K_PROC_MMAP_VA]); a program's heap, with no file behind it.}
 @item{@bold{pthread} (@racket[K_SYS_THREAD]): a thread is a process
 that runs in the caller's @deftech{address space}. The table moved out
 of the process into a @racket[k_space] (the table, a count of the
 processes in it, and where the next mmap and thread stack go); fork
 allocates a space of its own and copies the mappings, a thread takes
 one more count and the kernel maps a stack for it
 (@racket[K_PROC_THREAD_STACK_PAGES]). The pages are given back when
 the last process in the space exits; a thread's own stack is unmapped
 when it is reaped. @tt{pthread_create} starts the thread at a
 trampoline that calls the function and exits, so a function that
 returns ends its thread; @tt{pthread_join} is @tt{waitpid}, since the
 thread's parent is its creator.}
]

@bold{A bug the threads found.} A parent blocked in @tt{wait} is woken
by the child's exit with the code in r0, and the lines after the
suspension in the system call never run: @racket[hal_user_resume] does
not return into the call that suspended. The reap of the child was
written there, so a child waited for while it ran was never reaped
(its slot and pages stayed taken; the fork lesson's output had no line
@tt{proc 2 reaped}). Now the scheduler's loop reaps the child where it
wakes the parent, and the fork lesson prints the line.

The lesson's seventh run (argument 7) uses the names: @tt{dup} makes
descriptor 1 for the console, a pipe carries @tt{ping} from one
descriptor to the other (@tt{pipe: ping}), @tt{mmap} gives two pages
and a word at the end of the second is written, two threads each add
one to the program's variable (@tt{thread: 2}), and @tt{sleep(1)}
blocks for ten ticks. The report packs the facts: 4 bytes through the
pipe, the mmap'd word (0x5a5a), two thread writes, ten ticks asleep
(425140). Exit 8.

@margin-note{Not here: mutexes and condition variables (no two threads
run at once, so a write is never interrupted by another thread's
write), thread-local storage, detached threads, @tt{munmap}, @tt{exec}
from a thread (refused: its image is not its own to replace). Each
needs something the kernel does not have yet; see docs/HISTORY.md.}

@subsection[#:tag "guide-unix-wait"]{Unix: waiting for the other side}

A pipe with a reader and no bytes in it is the first thing a process
waits for that is not a child or a tick: the reader waits for the
writer, and the writer is another process, running or about to.
Milestone 9 (1) makes the wait work, and it comes down to one decision
about what a woken process does.

@bold{A woken call is made again, not resumed.} When a process blocks
in @tt{wait} or @tt{sleep}, the kernel knows what the answer is when it
wakes the process (the child's code, 0 for the sleep) and puts it in
r0. A read on a pipe does not know: when the reader is woken, the
bytes may be gone again, or there may be fewer than asked for. So the
kernel does not resume the call where it stopped. It backs the saved
pc up to the @tt{svc} instruction (@racket[hal_user_ctx_restart]: 2
bytes in Thumb, 4 in ARM) and when the process runs, it makes the same
system call again, with the same r0 to r3. The kernel answers it from
the start, this time with the bytes in the ring. The call was restarted
(@racket[k_proc_block] and @racket[k_proc_wake], @filepath{k_proc.c});
nothing in the kernel remembers that it was made before.

@margin-note{Linux does the same for a few calls (a @tt{read} on a
pipe, a @tt{wait}), and has to for a reason the lesson does not have:
a signal. A call interrupted by a signal is restarted with
ERESTARTSYS, and the registers are backed up past the trap, as here.
Only a call that has done nothing when it blocks can be restarted:
a read that has copied half its bytes into the program's buffer cannot
be made again from the start. That is why a pipe's read here copies
nothing until it has bytes.}

The pipe (k_pipe.c) keeps what the wait needs: a count of the open
descriptions of each end, and a bit per process for those blocked on
each side. The file layer (k_file.c) does the bookkeeping through two
more vnode hooks, @racket[opened] and @racket[closed], called when a
description is made and when the last descriptor of one is gone; two
more were needed by @secref["guide-unix-shell"] and replace the one
this lesson had: @racket[ready] answers whether a read or a write
would be answered now, and @racket[wait] puts the process among those
the vnode wakes. The file layer calls @racket[wait] when a read or
write whose file function returned @racket[K_VFS_WOULD_BLOCK] (the
pipe's way of saying "not now, later"), then blocks the process itself;
the call is made again when it runs. The four cases:

@itemize[
 @item{read, the pipe is empty, a write end is open: the reader is put
 in the read-side waiters and blocked; the write that puts bytes in
 wakes every reader on the pipe.}
 @item{read, the pipe is empty, no write end is open: 0, the end of
 the file. The last close of a write end wakes the readers so they see
 it.}
 @item{write, no room for all of it, a read end is open: the writer
 waits; a read that makes room wakes the writers.}
 @item{write, no read end is open: -1, a broken pipe, however much
 room there is.}
]

A vnode is made in one place now, @racket[k_vnode_init], which
zeroes it: the three hooks were added after four file systems each
filled a vnode by hand, and the first run of the lesson jumped to a
garbage pointer. A write of more than the pipe holds is refused rather
than waited for (it would wait forever), and a write that has to wait
puts nothing in (all of it, or wait).

@bold{The second bug the lesson found.} The parent read into its
buffer and the kernel died on the write: the page was read-only. It
was read-only because the parent had forked, and the kernel's copy
into user memory (@racket[k_user_out]) was a write the program's
fault handler never saw. Had the table let the kernel through, the
bytes would have landed in the page the child also mapped. The
kernel's write is the program's write: @racket[k_proc_user_writable]
copies the page first, exactly as the fault does, and @racket[k_user_out]
calls it before every copy.

The lesson's eighth run (argument 8): the parent makes a pipe and
forks; the child sleeps a second, writes @tt{ping} and exits with 3;
the parent closes its own write end, and its read blocks
(@tt{pipe read waits}) until the child writes. The next read is 0: the
child is gone, and the parent's write end is closed. A second pipe
with its read end closed refuses the write. The report packs the
facts (4 bytes, the end of file, the broken pipe, the child's code:
3411), and the parent exits with the child's code, 3.

@margin-note{Not here: a pipe that blocks a writer who wrote part of
its bytes, @tt{poll}, and a process that is blocked on a pipe with
nothing else left to run ends the run (@racket[k_proc_run] returns):
a deadlock is not detected, it is just the end of the family. The next
section adds @tt{select}.}

@subsection[#:tag "guide-unix-shell"]{Unix: a shell, a heap, and @tt{select}}

Milestone 9 (2) to (4) put the pieces a program needs to start other
programs on top of the pipes of the last section: @tt{execve} with
arguments, @tt{waitpid} for any child, @tt{dup2}, @tt{sbrk} and
@tt{select}. The lesson is a two-program shell, @filepath{unix/examples/sh.c},
that runs @filepath{unix/examples/echo.c}.

@bold{Arguments across an exec.} @tt{exec} took one number in r0; a
program that starts others needs a vector of strings. The strings live
in the old program's memory, which @racket[k_proc_execve] is about to
give back, so it copies them first: up to @racket[K_PROC_ARG_MAX] strings
of up to @racket[K_PROC_ARG_BYTES] bytes into kernel memory, through
@racket[k_user_str] and the old table. Then the table is released and
the new program loaded, and the strings are written onto the new stack
from its top down, the pointer array under them, a NULL after the last
pointer (the C convention), 4-byte aligned. The program starts with
@racket[argc] in r0 and @racket[argv] in r1, the way @racket[k_proc_spawn]
passes its one number. @tt{sh} uses @racket[argv[0]] as its name and
passes @racket{argv[1]} and on to the program it runs.

@bold{Any child, and the write that goes with it.} @tt{waitpid} took a
pid; @racket[K_PID_ANY] (all ones) means any child. The exit path in
@racket[k_proc_run] already woke a parent waiting for a child's code in
r0 and reaped the child there. @tt{waitpid} also writes the code to a
user address, and the first run of the lesson died on that write:
@racket[k_user_out] wrote through the table the CPU was using, the one
of the child that had just ended, and the parent's stack was not mapped
there (section translation fault at the parent's @tt{status}). The
write has to be the parent's. So a @tt{waitpid} that asked for the
code is woken by making its call again (@racket[hal_user_ctx_restart],
as a pipe wake does): the parent runs, finds the zombie, writes through
its own tables and copy on write, and reaps it. Only a @tt{wait} that
takes the code in r0 is answered by the exit path itself.

@bold{dup2.} A shell runs a program with the pipe as its standard input:
the child makes descriptor 0 a second name for the pipe's read end
(@racket[k_file_dup2]: the description of @tt{oldfd} under
@tt{newfd}, closing whatever @tt{newfd} was) and closes the pipe's
descriptors. The descriptor table grew to @racket[K_MAX_FDS] 8 and
the kernel's descriptions to @racket[K_OPEN_MAX] 16.

@bold{The heap.} @tt{sbrk} moves the end of the program's data: the
space keeps @racket[brk] (the first free byte after the loaded
segments) and @racket[brk_end] (the end of the pages mapped for it).
A positive delta maps pages up to the new end, zeroed; a negative one
unmaps the pages that become free; @racket[(sbrk 0)] is the current
end. The first run had a bug that the shell's lesson exposed: the
pages were counted from the page @racket[brk] is in, and the last page
of @tt{.bss} was mapped again, zeroed, with the program's globals in
it. The pages start at the next page boundary
(@racket[(brk + K_PAGE - 1)] rounded down).

@bold{select.} A process with two pipes waits for whichever is ready.
An @tt{fd_set} is one word, a bit per descriptor
(@racket[K_FD_SET_MAX] 32; @filepath{unix/compat/posix/sys/select.h}).
@racket[k_file_select] asks each vnode through its @racket[ready] hook
(1 answered now, 0 would block; NULL is always ready, a file or a
device); if anything asked about is ready, the sets are reduced to what
is and the count is the answer. If nothing is ready and something
asked about can become ready, the process is put on every such vnode's
wait list (@racket[wait]) and blocked, and the call is made again when
one of them wakes it. The second run found the pipe reading one byte
and then reporting the end of the file: the file layer ended a read at
the vnode's size, and a pipe's size is zero. A vnode that is a stream
(@racket[stream] in @racket[k_vnode]) has no position and no end by
size: its read function says when the bytes end. The same lesson found
pipes never given back: a pipe was free again only when both sides had
no description left, which the closed hook now does.

The lesson's ninth run (argument 9): the parent opens the console,
dups it, makes a pipe and forks; the child makes the pipe its
descriptor 0 and runs @tt{/bin/sh} with @racket{argv} @tt{sh}; the
parent writes three lines (@tt{echo one two}, @tt{nothing},
@tt{exit}), closes the write end and waits for any child. The shell
reads a byte at a time until a newline, cuts the line at spaces into
up to eight words, puts @tt{/bin/} in front of a word with no slash,
forks, and the child execs the program; a program that is not there
ends the shell's child with 127 and the shell says so; @tt{exit} ends
the shell. The report is 2 and 0 (the wait returned, the shell's code),
20, and the parent exits with 9.

The tenth run (argument 10): @racket[sbrk] makes 8 KB, the first and
last byte are written; three pipes; a child waits for a byte on the
third before it writes to the first (so the order is fixed); the
parent puts a byte in the second, and the first @tt{select} on both
names the second alone. The byte is read, the child is let go, and
the second @tt{select}, finding nothing, blocks until the child's write
wakes it and names the first alone. The report packs the facts, 191117,
and the parent exits with 10.

@margin-note{Not here: the shell has no quotes, no redirection and no
pipes between its programs (each is a descriptor or a pipe away);
@tt{sbrk} only grows and shrinks the end, there is no @tt{malloc};
@tt{select} has no timeout and no write sets (the hooks are there for
both); @tt{execve} has no environment, and a fault on a bad
@racket{argv} is the program's.}

@subsection[#:tag "guide-rtos-m2"]{RTOS: waiting without polling}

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

@subsection[#:tag "guide-rtos-m3"]{RTOS: the same kernel through the FreeRTOS API}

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

@subsection{Milestone 3: the FreeRTOS API on the same kernel}

@itemize[
 @item{@secref["guide-rtos-m3"] maps every FreeRTOS call to the anvil
  primitive it lands on and lists what the compat layer leaves out.}
]

@subsection[#:tag "guide-rtos-m4"]{RTOS: the same kernel through the AUTOSAR OS API}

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

@subsubsection[#:tag "guide-rtos-m4-gaps"]{What the port leaves out}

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

@subsection{Milestone 4: the AUTOSAR OS API on the same kernel}

@itemize[
 @item{@secref["guide-rtos-m4"] maps every AUTOSAR OS service to the
  anvil primitive it lands on, and @secref["guide-rtos-m4-gaps"]
  lists what the port leaves out and why.}
]

@subsection{Milestone 3 (unix): translation}

@itemize[
 @item{@secref["guide-unix-m3"] builds the first page table (1 MB
  sections), turns on the MMU and both caches from the bootstrap, and
  makes aborts report the fault address.}
]

@subsection{Milestone 4 (unix): user mode}

@itemize[
 @item{@secref["guide-unix-m4"] moves the kernel to the top half of the
  address space (TTBR1), gives a program its own table (TTBR0) and the
  unprivileged CPU mode, and opens the system call door in both
  directions.}
]

@subsection{Milestone 5 (unix): kernel threads}

@itemize[
 @item{@secref["guide-unix-m5"] gives the kernel threads with stacks of
 their own: a cooperative round-robin scheduler over a static array, and
 a stack swap written in assembly (@racket[hal_ctx_switch]).}
]

@subsection{Milestone 6 (unix): processes}

@itemize[
 @item{@secref["guide-unix-m6"] loads a program from an ELF file
 (@racket[k_elf_load]): the program is built apart from the kernel and
 mapped, copied and run from its file bytes.}
 @item{@secref["guide-unix-proc"] gives each run an address space of
 its own (@racket[k_proc_spawn], @racket[k_proc_run]) and the three
 system calls a Unix is built on: fork, wait and exit.}
 @item{Not yet: second-level pages (they arrive with copy on write,
 milestone 8).}
]

@subsection{Milestone 7 (unix): files}

@itemize[
 @item{@secref["guide-unix-m7"] gives the kernel files: character devices
 (@racket[k_dev_register]), a mount table and path lookup
 (@racket[k_vfs_lookup]), open file descriptions and descriptors
 (@racket[k_file_open]), a ROM file system (@racket[k_romfs_mount]) and
 exec (@racket[k_proc_exec]).}
 @item{Not yet: directories, dup, pipes, a writable file system (they
 arrive with milestone 8).}
 @item{The sixth run (argument 6) writes a file.}
]

@subsection{Milestone 8 (unix): scheduling}

@itemize[
 @item{@secref["guide-unix-m8"] gives the unix profile its scheduler: a
 round-robin loop over the @tt{RUNNING} processes (@racket[k_proc_run],
 @racket[pick_next]), processes that give up the CPU (@racket[K_SYS_YIELD])
 or block for a child (@racket[K_SYS_WAIT], state @tt{BLOCKED}), and
 preemption at the tick interrupt after a time slice
 (@racket[hal_user_preempt], @racket[K_PROC_QUOTA_TICKS]), with the tick
 count as a system call (@racket[K_SYS_TICKS]).}
 @item{@secref["guide-unix-dir"] gives the kernel directories: a path
 is resolved one component at a time by the file system that owns it
 (@racket[k_vfs_lookup], @racket[components_ok]), a directory vnode
 lists its entries (@racket[k_vfs_readdir]) and a read on it returns
 them one per call; the ROM image holds directories as records of
 records.}
 @item{@secref["guide-unix-ramfs"] gives the kernel a file system it
 can write (@racket[k_ramfs_mount] at @tt{/tmp}): a file vnode answers
 reads and writes through functions (@racket[k_vfs_read_fn],
 @racket[k_vfs_write_fn]), a file system that can create files says so
 to the mount table (@racket[k_vfs_create]), and open makes a file with
 @racket[K_OPEN_CREAT].}
 @item{@secref["guide-unix-cow"] gives user tables second-level
 tables of 4 KB pages (@racket[hal_mmu_user_map] on a page,
 @racket[hal_mmu_user_next_page] to walk one, @racket[hal_mmu_user_table_clear]
 to empty one), a page allocator with a count of tables per page
 (@filepath{unix/kernel/k_page.c}), and makes fork lazy: the child
 maps the parent's pages, read-only in both tables, and a write fault
 copies just that page (@racket[hal_user_fault],
 @racket[hal_mmu_user_protect], @racket[hal_mmu_user_page]).}
 @item{@secref["guide-unix-posix"] gives programs the POSIX names
 (@filepath{unix/compat/posix}): @tt{dup}, a pipe as a vnode whose read and
 write functions are a ring of bytes (@filepath{unix/kernel/k_pipe.c}),
 @tt{sleep} with a tick to wake on, @tt{mmap} at the space's next free
 address, and threads: processes that share an address space
 (@racket[k_space]).}
 @item{Not yet: priorities, timers that wake processes, locks
 in the kernel (not needed while a call is never interrupted by a
 switch); ".", "..", symlinks; a heap that grows (@racket[brk]; pages
 come from @racket[mmap]), a file behind @racket[mmap]; a disk.}
]

@subsection{Milestone 9 (unix): waiting, a shell, a heap, @tt{select}}

@itemize[
 @item{@secref["guide-unix-wait"] makes a process wait for another
 process through a file: a read on an empty pipe blocks and the write
 wakes it (@racket[k_proc_block], @racket[k_proc_wake]), a woken call
 is made again rather than resumed (@racket[hal_user_ctx_restart]),
 the pipe counts its open ends through the vnode's @racket[opened] and
 @racket[closed] hooks (end of file, a broken pipe), and the kernel's
 own writes into user memory go through copy on write
 (@racket[k_proc_user_writable]).}
 @item{@secref["guide-unix-shell"]: @tt{execve} with an argument vector
 (@racket[k_proc_execve], copied across the table change onto the new
 stack), @tt{waitpid} for any child (@racket[K_PID_ANY]) that writes
 the code through the woken parent's own tables, @tt{dup2}, @tt{sbrk}
 (@racket[k_proc_sbrk]) and @tt{select} over the vnode's @racket[ready]
 and @racket[wait] hooks; the shell and the @tt{echo} program.}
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
table so that the access can be retried (copy on write,
@secref["guide-unix-cow"]: a shared read-only page is copied, or
made writable when the writer is its only user); false when the
program is at fault and is to be stopped. Defined in
@filepath{unix/kernel/k_proc.c}.}

@subsection{User tables: @filepath{hal/mmu.h}, @filepath{unix/kernel/k_page.h}}

@defproc[(hal_mmu_user_map [table bytes?] [va exact-nonnegative-integer?] [pa exact-nonnegative-integer?] [size exact-nonnegative-integer?]) void?]{Maps
@racket[size] bytes of normal memory at user address @racket[va] to
physical address @racket[pa] in a user table, writable and executable
in user mode; both addresses page aligned (@racket[HAL_MMU_PAGE], 4 KB).
Each megabyte touched gets a level-2 table from the HAL's pool.}
@defproc[(hal_mmu_user_protect [table bytes?] [va exact-nonnegative-integer?] [size exact-nonnegative-integer?] [writable boolean?]) void?]{Changes
the permission of pages already mapped in a user table: not
@racket[writable] is user read-only, privileged write, the mark of a
page shared after fork. The caller flushes the TLB for the table the
CPU uses.}
@defproc[(hal_mmu_user_page [table bytes?] [va exact-nonnegative-integer?] [pa (box/c exact-nonnegative-integer?)] [writable (box/c boolean?)]) boolean?]{The
page mapped at @racket[va]: its physical address and write permission;
false when nothing is mapped there. How the copy-on-write fault reads a
table without touching descriptors.}
@defproc[(hal_mmu_user_next_page [table bytes?] [va (box/c exact-nonnegative-integer?)] [pa (box/c exact-nonnegative-integer?)] [writable (box/c boolean?)]) boolean?]{The
next page mapped at or after @racket[va], with @racket[va] set to it
(page aligned): the cursor for walking a whole table, as fork and the
release of an address space do. Call again with @racket[va] plus
@racket[HAL_MMU_PAGE].}
@defproc[(hal_mmu_user_table_clear [table bytes?]) void?]{Empties the
low half of a user table and gives its level-2 tables back to the pool;
for a process that is gone, after its pages are released.}
@defproc[(hal_mmu_user_unmap [table bytes?] [va exact-nonnegative-integer?]) void?]{Takes
one page out of a user table (a thread's stack page, when the thread is
reaped); the caller flushes the TLB afterwards.}
@defproc[(hal_mmu_tlb_flush) void?]{Forgets the cached translations;
needed after a change to a table the CPU is using.}

@subsection{Pages: @filepath{unix/kernel/k_page.h}}

@defproc[(k_page_alloc) exact-nonnegative-integer?]{A free page of the
arena (@racket[K_PAGE_ARENA_PA] to @racket[K_PAGE_ARENA_END], 8192 of 4
KB), zeroed, counted as mapped by one table; hal_panic when full.}
@defproc[(k_page_share [pa exact-nonnegative-integer?]) void?]{One more
table maps the page (fork).}
@defproc[(k_page_refs [pa exact-nonnegative-integer?]) exact-nonnegative-integer?]{How
many tables map the page; 0 for a free one.}
@defproc[(k_page_release [pa exact-nonnegative-integer?]) boolean?]{One
table stops mapping the page; true when that was the last and the page
is free again.}
@defproc[(k_page_in_arena [pa exact-nonnegative-integer?]) boolean?]{True
for an address inside the arena.}
@defproc[(k_page_kernel_va [pa exact-nonnegative-integer?]) bytes?]{The
kernel's own address for a physical page (bit 31 set).}

@defproc[(hal_ctx_make [stack-top exact-nonnegative-integer?] [entry procedure?] [arg any/c]) exact-nonnegative-integer?]{Cortex-A:
writes the stack frame a never-run kernel thread starts from, nine words
below @racket[stack-top] (rounded down to 8 bytes), and returns the stack
pointer for @racket[hal_ctx_switch]. The frame enters @racket[entry] with
@racket[arg] in r0 through @racket[hal_ctx_start]; a return from
@racket[entry] reaches @racket[hal_ctx_returned] and a panic.}

@defproc[(hal_ctx_switch [save (box/c exact-nonnegative-integer?)] [load exact-nonnegative-integer?]) void?]{Cortex-A:
swaps stacks. Pushes r4 to r11 and the return address, stores the stack
pointer in @racket[save], loads @racket[load] and pops the frame.
Assembly, in @filepath{hal/arm-a/context.S}. The caller masks interrupts
across the call.}

@section[#:tag "ref-threads"]{Kernel threads (unix)}

Defined in @filepath{unix/kernel/k_thread.h}. Cooperative: a thread runs
until it yields or exits.

@defproc[(k_thread_create [name string?] [fn procedure?] [arg any/c] [stack vector?] [stack-size exact-nonnegative-integer?]) thread?]{Registers
a thread running @racket[(fn arg)] on the stack @racket[stack], which
grows down from @racket[stack] plus @racket[stack-size]. The thread
starts at the next @racket[k_thread_start]; creating a thread while
threads run is a panic. At most seven threads.}

@defproc[(k_thread_start) void?]{Runs the created threads in creation
order until all have exited, then returns. The caller is thread 0: it
runs whenever no other thread is runnable.}

@defproc[(k_thread_yield) boolean?]{Switches to the next runnable
thread and returns true when that thread yields back; false when there
is none. From an interrupt handler it is a panic.}

@defproc[(k_thread_exit) void?]{Ends the calling thread. Never returns;
thread 0 cannot exit.}

@defproc[(k_thread_self) thread?]{The running thread.}
@defproc[(k_thread_name [t thread?]) string?]{The name given at creation.}
@defproc[(k_thread_count) exact-nonnegative-integer?]{Threads created so
far, not counting thread 0.}

@section[#:tag "ref-elf"]{ELF loader (unix)}

Defined in @filepath{unix/kernel/k_elf.h}.

@defproc[(k_elf_check [image bytes?] [size exact-nonnegative-integer?] [info (or/c false? (box/c k_elf-info?))]) boolean?]{Checks
that @racket[image] is an ELF @racket[k_elf_load] would load: a 32-bit
little-endian ARM executable whose every segment lies inside the file.
Fills @racket[info] when given; prints why not and returns false
otherwise.}

@defproc[(k_elf_load [image bytes?] [size exact-nonnegative-integer?] [segment procedure?] [ctx any/c] [info (box/c k_elf-info?)]) boolean?]{Checks
the image (@racket[k_elf_check]), then calls
@racket[(segment ctx vaddr src filesz memsz)] once per loadable segment
in file order; @racket[src] points into the file and the segment occupies
@racket[memsz] bytes at @racket[vaddr] at run time (the part beyond
@racket[filesz] is zeroed by the caller). Fills @racket[info] with the
entry address, the number of segments and the bytes copied. Prints why
and returns false on a bad image, or when a segment callback returns
false.}

@section[#:tag "ref-proc"]{Processes (unix)}

Defined in @filepath{unix/kernel/k_proc.h}. System calls:
@racket[K_SYS_FORK] (10), @racket[K_SYS_WAIT] (11), @racket[K_SYS_GETPID]
(12), @racket[K_SYS_EXEC] (13), @racket[K_SYS_TICKS] (14),
@racket[K_SYS_YIELD] (15), @racket[K_SYS_EXECVE] (29),
@racket[K_SYS_WAITPID] (30), @racket[K_SYS_SBRK] (32); exit stays the
HAL's @racket[HAL_SYS_EXIT].
@defthing[K_PROC_QUOTA_TICKS uint32?]{Ticks a process may run before the
scheduler takes the CPU away at the next tick; 2.}
@defthing[K_PID_ANY uint32?]{All ones: @tt{waitpid} for any child of
the caller.}
@defthing[K_PROC_ARG_MAX uint32?]{Strings @tt{execve} passes to the new
program: 8, each up to @racket[K_PROC_ARG_BYTES] (64) bytes.}

@defproc[(k_proc_spawn [path string?] [arg exact-nonnegative-integer?]) pid?]{Loads
the ELF file at @racket[path] (through @racket[k_vfs_lookup]) as a new
process named after the file, which starts with @racket[arg] in r0, and
returns its id, or 0 when the table is full or the path is not a
loadable ELF. The process runs at @racket[k_proc_run].}

@defproc[(k_proc_exec [path string?] [arg exact-nonnegative-integer?]) exact-integer?]{Replaces
the running process's program with the file at @racket[path], which
starts with @racket[arg] in r0, after @racket[k_elf_check] has accepted
it, and suspends the process; the scheduler runs the new program at the
process's next turn, with its open files kept; never returns then.
Returns -1, the program going on, when the path is not a loadable ELF.}

@defproc[(k_proc_execve [path string?] [argv exact-nonnegative-integer?]) exact-integer?]{The
same with an argument vector: @racket[argv] is a user address of an
array of user addresses of NUL-terminated strings ending in a NULL
pointer (up to @racket[K_PROC_ARG_MAX] of @racket[K_PROC_ARG_BYTES]
bytes, the rest dropped). The strings are copied into kernel memory
before the old table is released and written onto the new program's
stack, the array under them; the program starts with the count in r0
and the array's address in r1. -1 as for @racket[k_proc_exec].}

@defproc[(k_proc_sbrk [delta exact-integer?]) exact-integer?]{Moves the
end of the running process's data by @racket[delta] bytes: pages are
mapped (zeroed) up to the new end, or unmapped from the old one, and
the address of the old end is the answer; -1 when the process has no
space or the new end would be below the loaded segments.}

@defproc[(k_proc_run [pid pid?] [exit-code (box/c exact-nonnegative-integer?)] [faulted (box/c boolean?)]) exact-integer?]{The
scheduler: runs @racket[pid] and every process it forks, round robin,
until no process is @tt{RUNNING}, then returns @racket[pid]'s exit code
and whether it faulted. A process that yields stays @tt{RUNNING}; one
that waits for a child that still runs is @tt{BLOCKED} until the child
exits; one that has run @racket[K_PROC_QUOTA_TICKS] ticks is preempted at
the next tick (@racket[hal_user_preempt]).}

@defproc[(k_proc_syscall [nr exact-nonnegative-integer?] [a0 exact-nonnegative-integer?] [a1 exact-nonnegative-integer?] [a2 exact-nonnegative-integer?] [result (box/c exact-nonnegative-integer?)]) boolean?]{Kernel:
answers the system calls above and stores the program's r0 in
@racket[result]; false when @racket[nr] is not one of them, so the caller
call can try its own. @tt{fork} maps the parent's pages into the
child, read-only in both (copy on write), copies the parent's registers
into the child (r0 = 0) and returns the child's id to the parent.
@tt{sleep} blocks the process until @racket[a0] ticks have passed;
@tt{waitpid} (@racket[a0] the pid or @racket[K_PID_ANY], @racket[a1] a
user address for the code or 0) answers with the child's id and writes
the code through the caller's tables, or -1 for a pid that is not the
caller's child; @tt{sbrk} is @racket[k_proc_sbrk];
@tt{mmap} maps pages at the space's next free address and returns it;
@tt{thread} starts a thread in the caller's space. @tt{yield}, and
@tt{wait} for a child that still runs, do not
return to the caller: they suspend the process (@racket[hal_user_resume])
and the scheduler's loop goes on.}

@defproc[(k_proc_tick) void?]{The kernel's tick, called from the tick
interrupt: counts the running process's slice and the ticks since boot,
and makes a process whose @tt{sleep} is over RUNNING.}
@defproc[(k_proc_ticks) uint32?]{Ticks since the kernel's first tick;
what @racket[K_SYS_TICKS] returns.}

@defproc[(k_proc_current) pid?]{The running process; 0 outside
@racket[k_proc_run].}
@defproc[(k_proc_reap [pid pid?]) void?]{Frees a zombie's slot and gives
its pages back (@racket[k_page_release] for each page its table maps,
then @racket[hal_mmu_user_table_clear]).}
@defproc[(k_proc_block) void?]{Blocks the running process inside the
call it is making until @racket[k_proc_wake] names it; the call is then
made again from its start (@racket[hal_user_ctx_restart]), so only a
call that has done nothing when it blocks may block. Never returns.}
@defproc[(k_proc_wake [pid pid?]) void?]{Makes a process blocked by
@racket[k_proc_block] RUNNING, with its pc backed up to the trap
instruction; nothing for one that waits for a child or for a tick.}
@defproc[(k_proc_user_writable [va exact-nonnegative-integer?] [n exact-nonnegative-integer?]) void?]{Before
the kernel writes @racket[n] bytes at the user address @racket[va] for
the program, copies every page of the range the program shares since a
fork (copy on write), as the program's own write would have been.}

@section[#:tag "ref-files"]{Files (unix)}

System calls: @racket[K_SYS_OPEN] (20), @racket[K_SYS_READ] (21),
@racket[K_SYS_WRITE] (22), @racket[K_SYS_CLOSE] (23), answered by the
kernel's @racket[hal_user_syscall_handler] through the functions below,
with the program's bytes copied in and out by @racket[k_user_in] and
@racket[k_user_out].

@subsection{Devices: @filepath{unix/kernel/k_dev.h}}

@defproc[(k_dev_register [dev k_dev?]) boolean?]{Puts the device in the
table under its name; false when the table is full or the name is taken.
A @deftech{k_dev} holds a name, a @racket[read] and a @racket[write],
both between a kernel buffer and the device.}
@defproc[(k_dev_find [name string?]) (or/c false? k_dev?)]{The device with
that name.}
@defproc[(k_console_init) void?]{Registers the HAL's UART as the device
@tt{console} (@filepath{unix/kernel/k_console.c}).}

@subsection{Paths: @filepath{unix/kernel/k_vfs.h}}

@defproc[(k_vfs_mount [prefix string?] [lookup procedure?] [create (or/c procedure? #f)]) boolean?]{Mounts
a file system at @tt{/<prefix>}: @racket[(lookup path out)] answers for
the rest of the path below the mount point, components separated by
slashes, @racket[""] for the mount point itself; @racket[(create path out)]
makes a file there, and @racket[#f] means the file system is read-only.}
@defproc[(k_vfs_lookup [path string?] [out (box/c k_vnode?)]) boolean?]{Resolves
a path (@tt{/bin/user_hello}, @tt{/bin/etc/motd}, @tt{/tmp/hello},
@tt{/dev}) to a @deftech{k_vnode}: a device (@racket[K_VNODE_DEV]), a
file (@racket[K_VNODE_FILE], with its size and its read and write
functions) or a directory (@racket[K_VNODE_DIR], with its listing
function). False for a malformed path (empty component, @tt{"."},
@tt{".."}, a component over @racket[K_VFS_NAME_MAX]) and for a file in
the middle of a path.}
@defproc[(k_vnode_init [out k_vnode?] [name string?]) void?]{Makes
@racket[out] a vnode of no kind with the name and every function pointer
NULL; a file system starts here and fills in what it has.}
@defproc[(k_vfs_read_fn) contract?]{A file's read function: up to
@racket[n] bytes from @racket[pos] into a kernel buffer; the number
read, 0 at the end, @racket[K_VFS_WOULD_BLOCK] (-2) when it has nothing
now but would later (a pipe): the file layer then waits on the vnode
(@racket[k_vfs_wait_fn]) and blocks the process, and the call is made
again. A stream vnode (@racket[stream]) has no position and its end is
what the read function says, not the size.}
@defproc[(k_vfs_write_fn) contract?]{The same for a write: the number
written, -1 refused, @racket[K_VFS_WOULD_BLOCK] when it has no room
now but would later.}
@defproc[(k_vfs_notify_fn) contract?]{@racket[opened] and @racket[closed]:
called by the file layer when a description of the vnode is made and
when the last descriptor of one is gone; how a pipe counts its open
ends.}
@defproc[(k_vfs_ready_fn) contract?]{The vnode's @racket[ready] hook:
whether a read (or a write, @racket[write] true) at @racket[pos] would
be answered now (1) or blocks (0); NULL is always ready (a file, a
device). @racket[k_file_select] asks it of every descriptor in the
sets.}
@defproc[(k_vfs_wait_fn) contract?]{The vnode's @racket[wait] hook: puts
the running process among those the vnode wakes (@racket[k_proc_wake])
when a read (or a write) can be answered; the caller then blocks the
process (@racket[k_proc_block]) and the call is made again when it
runs.}
@defproc[(k_vfs_create [path string?] [out (box/c k_vnode?)]) boolean?]{Makes
a file at the path in the file system mounted there; false when the
file system is read-only or has an entry there already.}
@defproc[(k_vfs_readdir [dir k_vnode?] [index exact-nonnegative-integer?] [name (box/c string?)]) boolean?]{The
entry of the directory at @racket[index], in the file system's order;
false past the last one and for a vnode that is not a directory.}
@defproc[(k_vfs_read_fn [file k_vnode?] [pos exact-nonnegative-integer?] [buf bytes?] [n exact-nonnegative-integer?]) exact-integer?]{The
type of a file's read function: up to @racket[n] bytes from @racket[pos]
into a kernel buffer, 0 at the end.}
@defproc[(k_vfs_write_fn [file k_vnode?] [pos exact-nonnegative-integer?] [buf bytes?] [n exact-nonnegative-integer?]) exact-integer?]{The
type of a file's write function: @racket[n] bytes at @racket[pos],
extending the file's size in the vnode; -1 when the file system has
no room.}

@subsection{Open files: @filepath{unix/kernel/k_file.h}}

@defproc[(k_file_open [pid pid?] [path string?] [flags exact-nonnegative-integer?]) exact-integer?]{Opens
the path for the process: a new open file description (the vnode and a
position) and the process's lowest free descriptor. -1 when the path
does not resolve or a table is full. @racket[K_OPEN_CREAT] makes the
file when it is not there and the file system can create it.}
@defproc[(k_file_read [pid pid?] [fd exact-integer?] [buf bytes?] [n exact-nonnegative-integer?]) exact-integer?]{Reads
up to @racket[n] bytes into the kernel buffer through the vnode's read
function; 0 at end of file, -1 on a bad descriptor. On a directory, one
name per call, NUL-terminated (when @racket[n] is at least the name's
length plus one), 0 at the end of the list.}
@defproc[(k_file_write [pid pid?] [fd exact-integer?] [buf bytes?] [n exact-nonnegative-integer?]) exact-integer?]{Writes
to a device or, through the vnode's write function, to a file; -1 on a
bad descriptor or a read-only file system.}
@defproc[(k_file_close [pid pid?] [fd exact-integer?]) exact-integer?]{Closes
the descriptor, the description when that was its last one.}
@defproc[(k_file_open_vnode [pid pid?] [vnode k_vnode?] [flags exact-nonnegative-integer?]) exact-integer?]{Opens
a vnode the kernel holds (a pipe's end) under the flags; -1 when no
descriptor or description is free.}
@defproc[(k_file_dup [pid pid?] [fd exact-integer?]) exact-integer?]{A
new descriptor for the same open file description (the same position);
-1 when nothing is free or @racket[fd] is bad.}
@defproc[(k_file_dup2 [pid pid?] [oldfd exact-integer?] [newfd exact-integer?]) exact-integer?]{The
same, under @racket[newfd] (closed first when open), which is the
answer; -1 as for @racket[k_file_dup], or for a @racket[newfd] out of
range.}
@defproc[(k_file_select [pid pid?] [nfds exact-nonnegative-integer?] [readfds (or/c false/c box?)] [writefds (or/c false/c box?)]) exact-integer?]{Asks
every descriptor below @racket[nfds] that is set in @racket[readfds]
and @racket[writefds] (each a word of bits, @racket[K_FD_SET_MAX]
descriptors) whether it can be read or written now (@racket[k_vfs_ready_fn]);
the sets are reduced to those that can, and the count is the answer.
Nothing ready and something that can become ready: the process waits on
each such vnode and is blocked; the call is made again when one wakes
it. -1 for a set descriptor that is not open. Either set may be NULL.}
@defproc[(k_file_fork [parent pid?] [child pid?]) void?]{The child's
descriptors are the parent's, sharing the descriptions.}
@defproc[(k_file_exit [pid pid?]) void?]{Closes every descriptor of the
process.}

@subsection{The ROM file system: @filepath{unix/kernel/k_romfs.h}}

@defproc[(k_romfs_mount [image bytes?] [size exact-nonnegative-integer?]) boolean?]{Mounts
the image at @tt{/bin}, read-only. The format is a sequence of 4-byte aligned
records: @tt{'K'} and a kind byte (@tt{R} a file, @tt{D} a
directory), the name length (2 bytes), the size (4 bytes), the
NUL-terminated name, the data; a record of eight zero bytes ends every
stream. A file's data is its bytes; a directory's data is a stream of
its entries. The build tool writes it (@racket[build-romfs] in
@filepath{tools/build.rkt}); a file named @tt{dir/name} in its file list
becomes the record @tt{name} in the directory @tt{dir}.}

@subsection{The RAM file system: @filepath{unix/kernel/k_ramfs.h}}

@defproc[(k_ramfs_mount) void?]{Mounts a writable file system at
@tt{/tmp}: @racket[K_RAMFS_FILES] files, flat, each up to
@racket[K_RAMFS_MAX_PAGES] pages of @racket[K_PAGE] (@filepath{unix/kernel/k_page.h}),
made by @racket[k_file_open] with @racket[K_OPEN_CREAT], gone at reset. A
read or write goes a page at a time; a page the file never reached
reads as zero.}

@subsection{Pipes: @filepath{unix/kernel/k_pipe.h}}

@defproc[(k_pipe_create [rd (box/c k_vnode?)] [wr (box/c k_vnode?)]) boolean?]{Makes
a pipe (a ring of @racket[K_PIPE_BYTES] bytes, at most @racket[K_PIPE_MAX]
of them) and fills @racket[rd] and @racket[wr] with its ends as file
vnodes: open each with @racket[k_file_open_vnode]. A read on the empty
pipe blocks until a write puts bytes in (the number read) or the last
write end is closed (0); a write that does not fit blocks until a read
makes room, returns -1 with no read end open, and is refused when it is
longer than the pipe.}

@subsection{The POSIX layer: @filepath{unix/compat/posix}}

The layer is four headers of static inline functions, one system call
each; the manual gives them here as the program sees them.

@defproc[(open [path string?] [flags exact-integer?]) exact-integer?]{@tt{unistd.h};
@tt{O_RDONLY}, @tt{O_WRONLY}, @tt{O_RDWR}, @tt{O_CREAT} are in
@tt{fcntl.h}. The same file has @racket[read], @racket[write],
@racket[close], @racket[dup], @racket[dup2], @racket[pipe],
@racket[fork], @racket[waitpid] (a pid, or -1 for any child; the code
goes to the second argument), @racket[getpid], @racket[_exit],
@racket[execv] (a program and its argument vector) and @racket[sleep]
(seconds, rounded to whole ticks); @racket[sbrk] moves the end of the
data and returns the old end.}
@defproc[(select [nfds exact-nonnegative-integer?] [readfds (or/c false/c fd-set?)] [writefds (or/c false/c fd-set?)]) exact-integer?]{@tt{sys/select.h};
@racket[fd_set] is a word of bits (@racket[FD_ZERO], @racket[FD_SET],
@racket[FD_ISSET]); waits until a descriptor of the sets can be read
or written, leaves in the sets the ones that can and returns how
many, or -1. No timeout here; the sets may be NULL.}
@defproc[(pthread_create [thread (box/c pthread-t?)] [fn procedure?] [arg any/c]) exact-integer?]{@tt{pthread.h};
starts a thread (@racket[K_SYS_THREAD]) running @racket[(fn arg)] in
the caller's address space; with @racket[pthread_join]
(@racket[waitpid] on the thread) and @racket[pthread_exit].}
@defproc[(mmap [addr any/c] [len exact-nonnegative-integer?]) bytes?]{@tt{sys/mman.h};
zeroed pages for @racket[len] bytes at the address space's next free
address (@racket[K_SYS_MMAP]); @racket[addr] is ignored.}

@subsection{User memory: @filepath{unix/kernel/k_user.h}}

@defproc[(k_user_in [dst bytes?] [src exact-nonnegative-integer?] [n exact-nonnegative-integer?]) void?]{Copies
@racket[n] bytes from a user address into a kernel buffer; the caller
bounds @racket[n].}
@defproc[(k_user_out [dst exact-nonnegative-integer?] [src bytes?] [n exact-nonnegative-integer?]) void?]{The
other way.}
@defproc[(k_user_str [dst string?] [src exact-nonnegative-integer?] [max exact-nonnegative-integer?]) boolean?]{Copies
a NUL-terminated string from a user address, at most @racket[max] - 1
bytes; false when it is longer.}

@defproc[(hal_user_syscall_handler [nr exact-nonnegative-integer?] [a0 exact-nonnegative-integer?] [a1 exact-nonnegative-integer?] [a2 exact-nonnegative-integer?]) exact-nonnegative-integer?]{Kernel:
answers a system call the program made with @racket[hal_user_syscall].
The arguments are the program's r0 to r3; the result becomes the
program's r0. Called with the kernel's table in TTBR1 and the program's
in TTBR0, so user addresses in the arguments translate, and nothing
else about the program is trusted.}

@section[#:tag "ref-mmu"]{MMU}

Only the unix profile has an MMU; the interface is in
@filepath{hal/mmu.h} and the implementation for ARMv7-A in
@filepath{hal/arm-a/mmu.c}. Translation is on before any C runs
(@filepath{hal/arm-a/startup.S}); these calls add to the kernel's table
and hand the low half of the address space to a program.

@defproc[(hal_mmu_map_ram [pa exact-nonnegative-integer?] [size exact-nonnegative-integer?]) exact-nonnegative-integer?]{Maps
@racket[size] bytes of normal memory (cacheable, executable, privileged
only) at physical address @racket[pa] into the kernel's half of the
address space and returns the kernel's address of the region. Both
arguments follow the 1 MB granularity: @racket[pa] must be aligned to
1 MB and @racket[size] is rounded up.}

@defproc[(hal_mmu_map_dev [pa exact-nonnegative-integer?] [size exact-nonnegative-integer?]) exact-nonnegative-integer?]{Maps
device memory (not cached, not executable, accesses kept in order,
privileged only) and returns the kernel's address of it. Every
peripheral register access goes through the address this returns.}

@defproc[(hal_mmu_on) boolean?]{True while the MMU translates.}

@defproc[(hal_mmu_sections) exact-nonnegative-integer?]{Number of 1 MB
sections the kernel's table maps.}

The calls that write a program's own table (@racket[hal_mmu_user_map]
and the rest, in pages of 4 KB) are listed under User tables above.

@defproc[(hal_mmu_user_switch [table (vector/c exact-nonnegative-integer?)]) void?]{Makes
@racket[table] the one the CPU uses for the low half of the address
space (TTBR0) and flushes the TLB. The kernel's half is unaffected.}

@defproc[(hal_mmu_user_clear) void?]{Puts the kernel's table back in
TTBR0, so the kernel's own mappings of the low half apply again. Called
by the HAL when a program stops.}

@defproc[(hal_user_syscall [nr exact-nonnegative-integer?] [a0 exact-nonnegative-integer?] [a1 exact-nonnegative-integer?] [a2 exact-nonnegative-integer?]) exact-nonnegative-integer?]{User
program: traps into the kernel (@filepath{hal/user.h}). @racket[nr] is
@racket[HAL_SYS_EXIT] to end the program with @racket[a0] as its exit
code; other numbers belong to the kernel's
@racket[hal_user_syscall_handler].}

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