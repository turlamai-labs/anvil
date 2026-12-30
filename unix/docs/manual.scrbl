#lang scribble/manual
@(require scribble/example)

@title{Bellows}
@author{Ji Ren}

A Unix-style kernel for Cortex-A7 application processors, the second
of the two systems in this repository: kernel threads, page tables, user
mode,
system calls, ELF programs, pipes and a shell, each built on the one
before it. The shared introduction, the kernel-versus-system chapter
and the HAL reference are in @filepath{docs/common.scrbl}.

@table-of-contents[]

@include-section["../../docs/common.scrbl"]

@section[#:tag "guide-unix-m1"]{Bellows: boot on Cortex-A7}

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

@section[#:tag "guide-unix-m2"]{Bellows: the interrupt path}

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

@section[#:tag "guide-unix-m3"]{Bellows: translation}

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

@section[#:tag "guide-unix-m4"]{Bellows: user mode}

Milestone 4 moves the kernel into the top half of the address space and
runs a program in the bottom half with less privilege than the kernel.
The MMU does the separation; the CPU mode does the enforcement; the
@tt{svc} instruction is the only door between them.

@subsection{One table, two windows}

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

@subsection{The two modes}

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

@subsection{System calls}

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

@subsection{What the lesson shows}

@filepath{unix/examples/user_hello.c} runs twice. With argument 0 it
also reads the kernel's text; that read is a section permission fault
with the address in it, the HAL stops the program, and the kernel
continues at the next line. With argument 1 it exits through the system
call, and the kernel prints the exit code. A fault in a program is a
line of output, not a dead kernel.

What this milestone does not do, and milestone 6 will: run more than one
program, load a program from a file, and map anything finer than 1 MB.

@section[#:tag "guide-unix-m5"]{Bellows: kernel threads}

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

@section[#:tag "guide-unix-m6"]{Bellows: loading an ELF}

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

@section[#:tag "guide-unix-proc"]{Bellows: processes}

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

@section[#:tag "guide-unix-cow"]{Bellows: pages and copy on write}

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

@section[#:tag "guide-unix-m7"]{Bellows: files}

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

@section[#:tag "guide-unix-m8"]{Bellows: scheduling}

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
slices, the way a time-sharing system does. Priorities and timers that
wake processes are not here yet: docs/ROADMAP.md.}

@section[#:tag "guide-unix-tickless"]{Bellows: sleeping without a tick}

Every process asleep is a processor that wakes ten times a second for
nothing: the tick runs, @racket[k_proc_tick] finds no slice to count and
no sleeper whose time has come, and the idle loop executes the sleep
instruction again. The RTOS track stopped that in @secref["guide-rtos-m5"]
through a HAL protocol, @racket[hal_tick_sleep] and
@racket[hal_tick_wake]; this chapter is the same protocol on the other
port, which is the point of writing it once in @filepath{hal/hal.h}.

The pieces, from the bottom up:

@itemize[
 @item{@filepath{hal/arm-a/gtimer.c}: the one-shot. The generic timer's
  comparator is loaded once for the whole sleep, @tt{CNTFRQ / hz}
  counter increments per tick, and the periodic tick is simply not
  restarted until the sleep ends. The value register is 32 bits, so one
  sleep covers at most @tt{2^31 / increments-per-tick} ticks (about 5
  minutes at 62.5 MHz and 10 Hz); the idle loop asks again after that.
  On wake the counter says how many ticks passed, and the fraction of a
  tick that remains becomes the first, shorter period of the restarted
  tick, so the phase of the tick is kept.}
 @item{@filepath{hal/arm-a/arm-a.c}, the timer handler. The sleep is
  taken with interrupts masked, so when the one-shot fires nobody takes
  its interrupt: @racket[hal_tick_wake] sees the timer's condition met,
  counts the loaded ticks itself and leaves the interrupt for later.
  The controller is told the line is edge-triggered
  (@racket[hal_gic_set_edge]) so that interrupt is latched, and the
  handler acknowledges it through @racket[arm_a_timer_take_oneshot]
  without counting a tick. Without that handshake the sleep would be
  counted twice, once by the counter and once by the interrupt.}
 @item{@filepath{unix/kernel/k_proc.c}, the idle loop. When no process
  is @tt{RUNNING} and some process sleeps until a tick, the loop masks
  interrupts, finds the earliest @tt{wake_tick}, has the HAL stop the
  tick and sleeps until it; on wake it adds the ticks that passed, wakes
  every sleeper whose time has come and lets interrupts in again. A
  process blocked on something that is not a time (a pipe, a lock)
  keeps the loop from stopping anything, because nothing would wake it
  but an interrupt. @racket[k_proc_idle_stats] reports how many sleeps
  were taken and how many ticks passed that way.}
 @item{@filepath{unix/examples/main.c}: the measurement. The lesson's
  programs sleep for seconds and for parts of a second; the last line of
  the run, @tt{idle: 45 sleeps, 45 ticks with the tick stopped}, says
  that those ticks passed without one tick interrupt (each sleep with a
  deadline stops the tick for exactly that long).}
]

The two ports differ in one thing a reader should notice. On Cortex-M
the pending-state register says whether a tick became pending between
masking interrupts and stopping the tick; on Cortex-A the equivalent is
the timer's own status bit, read before the timer is disabled, since a
disabled timer reports no condition. Both end with the same answer:
@racket[hal_tick_sleep] returns @racketid{#f} and the tick runs on, so a
tick is never lost, only repeated.

@itemize[
 @item{@bold{What a reader should take away.} The protocol is the same
  on both ports and the hardware is not: a 24-bit SysTick reload, a
  32-bit generic timer value, a pending bit here, a latched edge there.
  That is what a HAL boundary is for. The scheduler's part, the earliest
  deadline, is written once per kernel because the two kernels keep
  their time differently.}
 @item{@bold{What is left for a board.} The sleep instruction is all the
  virtual machine has; a real Cortex-A has wait-for-interrupt and
  wait-for-event modes and clock gating, which belong in
  @racket[hal_board_sleep] for that board.}
]

@section[#:tag "guide-unix-signals"]{Bellows: signals and alarms}

A process runs until it asks for something, and the kernel answers when
the thing is there. A signal is the other direction: something happened
to a process that did not ask, the timer counted a second, a pipe broke,
another process said ``die'', and the kernel interrupts whatever the
process was doing to tell it. Milestone 11 adds the delivery.

@bold{A signal is a bit.} Each process has a word of pending signals and
a word of blocked ones (@tt{sig_pending}, @tt{sig_mask} in
@filepath{unix/kernel/k_proc.c}); @racket[k_proc_signal] sets a bit, and
the number of the signal is its bit. Ten of them have the POSIX numbers:
@racket[K_SIG_HUP] 1 through @racket[K_SIG_TERM] 15 and
@racket[K_SIG_CHLD] 17, the same values a Linux program would use, so the
header @filepath{unix/compat/posix/signal.h} only names them.

@bold{Delivery is at the return from a call, or at a switch.} A signal
is taken by @tt{signal_take}, which the run loop calls at two places:
when it is about to enter a process after a switch, and when a system
call has returned (@racket[k_proc_syscall] wraps the call and, if a
deliverable signal is pending, suspends the process as if the call had
blocked; the loop then takes the signal before the process runs on).
Nothing is delivered inside an interrupt handler: a handler runs in the
process's own mode, with its own stack, at a moment the process is not
executing.

What the kernel does with a pending signal depends on what the process
asked for, through @racket[K_SYS_SIGACTION]:

@itemize[
 @item{Default (@racket[K_SIG_DFL]) and the signal is
  @racket[K_SIG_CHLD]: nothing, the default for a child having stopped
  is to ignore it.}
 @item{Default for anything else: the process is killed. The loop
  exits it with the code @tt{128 + n}, and the kernel prints
  @tt{killed by signal 15} for a @tt{SIGTERM}. @tt{SIGKILL} and
  @tt{SIGSTOP} can be neither caught nor blocked, so the default is
  all there is for them.}
 @item{Ignored (@racket[K_SIG_IGN]): the bit is cleared and nothing
  else happens. The shell ignores @racket[K_SIG_PIPE] that way, and so
  does the lesson's eighth program, so a write to a pipe nobody reads
  returns -1 instead of ending the program.}
 @item{A handler: the kernel saves the process's registers into
  @tt{sig_ctx}, blocks every signal but @tt{SIGKILL} for the length of
  the handler, puts the signal number in @tt{r0}, sets @tt{lr} to the
  trampoline the program gave with its handler and the pc to the
  handler. The trampoline is one system call,
  @racket[K_SYS_SIGRETURN], to which the kernel answers by restoring
  @tt{sig_ctx}: the interrupted instruction runs again from where it
  was.}
]

@bold{Nothing is pushed on the user's stack.} A Unix saves the frame of
the interrupted call on the user stack and returns to a trampoline the
library places there; Bellows keeps the frame in the process's record
and leaves the stack alone. The program's part is therefore one
function, @tt{__bellows_sigreturn}, which @filepath{signal.h} defines
as a static inline that makes the call. This is also why a handler
cannot nest here: a second signal that comes while the first handler
runs stays pending, and is taken after the return, because the mask
covers everything but @racket[K_SIG_KILL], which ends the process from
inside the handler.

@itemize[
 @item{@bold{The alarm.} @racket[K_SYS_ALARM] sets @tt{alarm_tick} in
  the process's record; @tt{alarms_due}, called from the tick and from
  the tickless wake (@secref["guide-unix-tickless"]), sends
  @racket[K_SIG_ALRM] to every process whose tick has come. The idle
  loop takes an alarm as a wake time, so a process that sleeps for an
  alarm sleeps with the tick stopped.}
 @item{@bold{The mask.} @racket[K_SYS_SIGPROCMASK] replaces, adds to
  or removes from the blocked set and returns the set before, which is
  how a program blocks a signal around a critical section.}
 @item{@bold{kill.} @racket[K_SYS_KILL] sends a signal to a process;
  pid 0 means every process but the caller. A @tt{SIGKILL} to a
  process blocked in a call (a pipe, a lock, a sleep) makes it RUNNING
  at once, with nothing restarted: the next pass through the loop takes
  the signal and the process ends. Any other signal waits for the call
  to return; a process blocked in @tt{read} gets @racket[K_SIG_USR1]
  when the read does. The shell's @tt{kill} command uses this call.}
 @item{@bold{After a fork or an exec.} A child inherits the handlers,
  the mask and the trampoline and starts with no signal pending. An
  @racket[exec] keeps what was ignored (POSIX keeps an ignored signal
  ignored across an exec) and returns every handler to the default:
  the address of a handler belongs to the program that left.}
 @item{@bold{Zombies left behind.} A process killed before it reaped
  its children leaves them as zombies, since nobody waits for them.
  The reallocation of orphans to a root process is a later milestone.}
]

@filepath{unix/examples/main.c} runs the eleventh program with these
excerpts, the lines the smoke test looks for:

@verbatim{
[signal] SIGALRM handler ran over the loop
[signal] SIGUSR1 handler ran as raise returned
[unix  ] proc 1 (user_hello) killed by signal 15
[unix  ] kmain: process 1 gone with code 143
}

The program asks for @racket[K_SIG_ALRM] and @racket[K_SIG_USR1], arms
a one-second alarm and spins until the handler has counted it (the
kernel preempts the spin every slice, so the alarm arrives through the
tickless wake only if nothing else runs). Then @tt{raise}, the
@tt{kill} of a signal to oneself, returns through the wrapper that
takes the pending @racket[K_SIG_USR1] before the program's next
instruction. Last the program resets @racket[K_SIG_TERM] to the
default and raises it, and the kernel's exit path prints the two lines
above.

@itemize[
 @item{@bold{What a reader should take away.} A signal is not an
  interrupt: it is a bit the kernel sets and takes at a boundary it
  controls, between two instructions of the process. The hard part of
  every Unix signal implementation is the frame, where to save the
  registers so that a handler can return to the exact place; the
  trampoline is the answer in both, and the difference is only whose
  stack holds the frame.}
 @item{@bold{What is not here yet.} A blocking call is not interrupted
  by a signal that has a handler (@racket[EINTR], the -1 a Linux call
  returns when a handler ran); @racket[sigaction] as a structure with
  flags; the real-time signals; orphaned children adopted by another
  process.}
]

@section[#:tag "guide-unix-mkdir"]{Bellows: directories one can make}

The directories of milestone 8 were in the ROM image, written by the
build tool, and the writable file system of the same milestone was
flat: @filepath{unix/kernel/k_ramfs.c} had a table of files and nothing
else. A directory a program makes itself, a working directory and
@tt{unlink} are what milestone 12 adds, and the three meet in one
place: the path.

@bold{A path is cleaned before any file system sees it.}
@racket[k_vfs_normalize] takes the path as the program wrote it and the
working directory of the process, and writes the path as the kernel
will use it: absolute, with @tt{"."} dropped and @tt{".."} resolved
against the component before it (the root's @tt{".."} is the root),
repeated slashes collapsed, no slash at the end. A relative path is the
working directory with the path under it. This is done by name, before
the walk, and that is correct here because nothing is mounted inside a
directory and there are no symbolic links; a Unix with symlinks
resolves @tt{".."} during the walk, since a link's parent is not where
the name says.

@bold{A directory is an entry with children.} The RAM file system's
table now holds directories and files alike (@racket[k_ramfs_node]):
each has a name and the index of the entry that holds it, and the root
is its own parent. A lookup walks the cleaned path one component at a
time, each component being a child of the entry the last one named,
and fails when a component in the middle is a file. A directory's
listing is the scan of the table for the entries whose parent it is.
@tt{mkdir} and @racket[K_OPEN_CREAT] both find the parent of the last
component (@tt{parent_of}) and make a child in it; the difference is
one flag.

@bold{The working directory belongs to the process.} Each process has
a clean absolute path in its record (@tt{cwd}); @racket[k_proc_cwd]
gives it to the file layer, which hands it to every lookup, so a
program that says @tt{open("f.txt")} gets the file of the directory it
is in. @racket[K_SYS_CHDIR] checks that the path is a directory before
it stores the cleaned form, as Unix does. A child inherits the working
directory at fork, and an @racket[exec] keeps it: the new program starts
where the old one was.

@bold{Removing a name.} @racket[k_vfs_remove] removes a file (and gives
its pages back to the arena, @racket[k_page_release]) or a directory
that has no child. The file layer refuses one thing a Unix allows:
removing a file some process still has open. Unix keeps the open file
whole and only the name disappears; Bellows holds the file by its
address in the file system, and the slot would be reused for the next
file while the old description still pointed there, so
@racket[k_file_unlink] says -1 instead.

The twelfth program (@filepath{unix/examples/user_hello.c}) runs
through it with one bit per step, so a failed step names itself in the
report:

@verbatim{
[unix  ] proc 1: chdir /tmp/d12
[dirs] made, entered, cleaned and removed
[unix  ] user reports 4095
}

@itemize[
 @item{@bold{What a reader should take away.} Path cleaning is the
  kernel's, the directory is the file system's: the first decides what
  the names mean, the second what a name is bound to. A real Unix adds
  the symbolic link, and then the two have to be done together, which
  is why @tt{".."} is resolved during the walk there.}
 @item{@bold{What is not here yet.} No @tt{stat} (a program learns the
  kind of an entry from @tt{open}, @tt{mkdir} and @tt{rmdir} failing);
  no renaming; a file that was written stays in the table's pages
  until removed or reset; no directory listing through a system call
  (the listing is the kernel's @racket[k_vfs_readdir]).}
]

@section[#:tag "guide-unix-shell2"]{Bellows: a shell with pipes, files and background jobs}

The shell of milestone 9 ran one program per line and cut the line at
spaces. Milestone 13 makes it a shell: a line is a job of up to three
programs (@filepath{unix/examples/sh.c}), with a file in place of a
program's input or output, a pipe between neighbours, and a job that
runs in the background while the shell goes on to the next line.

@bold{Words first, operators after.} A Unix shell reads a line in two
steps. @racket[next_token] cuts it into words and operators
(@tt{<}, @tt{>}, @tt{|}, @tt{&}): a word is a run of characters that
are not separators, with a quoted part keeping the spaces inside it and
a backslash taking the next character as it is. The quotes go: the
word is compacted in place, which is why it only gets shorter, and
what the rest of the shell sees is the word itself. Then
@racket[parse] builds the job: a word is an argument of the current
program, @tt{<} and @tt{>} take the next word as a file name,
@tt{|} ends the program's arguments and starts the next program, and
@tt{&} ends the line and marks the job as background. An operator with
nothing around it (@tt{|} first, @tt{&} followed by more) is not a job,
and the shell says so rather than guessing.

@bold{One child per program, a pipe between neighbours.} Running the job
is what the shell of milestone 9 did, once per program: a pipe is made
for each pair of neighbours, a child is forked per program, and the
child puts the ends it uses on descriptor 0 and 1 (@racket[dup2]) and
closes every other end, so that the end of the pipe is seen by the
program after it and not held open by the one before. For a file, the
child opens it read-only for @tt{<}, and for @tt{>} with
@tt{O_WRONLY | O_CREAT | O_TRUNC}, and @racket[dup2] puts it on the
descriptor; the open file description is shared by the two descriptors
until the child closes the original one. The shell waits for all of
the job's children, in a row.

@bold{A position that moves.} @tt{O_TRUNC} is new, and so is the
@racket[truncate] hook of a vnode (@racket[k_vfs.h]): the file layer
asks the file system to make the file empty before the open is
complete, and clears the flag so that it does not reach the description
(this is a flag of the open, not of the file). The first run of the
lesson found a bug older than this milestone: @racket[k_file_write] did
not move the description's position after a write, so a second write to
the same file went over the first. Every earlier lesson wrote a file
in one call and never saw it. A write to a file now moves the position
by what was written; a pipe (@racket[stream]) has no position to move.

@bold{The working directory of a shell.} @tt{cd} is a command of the
shell itself, as it is in Unix: a program cannot change the directory
of the program that ran it. @tt{mkdir} and @tt{rmdir} are built in too,
for the same reason the shell runs them itself: there is no
@tt{/bin/mkdir} in the ROM image, and a shell that forked and exec'd
would fail. The four built-in commands are the words @tt{exit},
@tt{cd}, @tt{mkdir} and @tt{rmdir}, checked before the shell forks
anything (@racket[word_is]); a word that is not one of them is a
program under @tt{/bin}.

@bold{Background jobs, and a wait that does not wait.} A job that ends
with @tt{&} is run like any other and not waited for: the shell
prints the next prompt at once. Before each prompt and before it
exits, the shell asks for any child without blocking
(@racket[waitpid] with @racket[WNOHANG], the third argument): the call
returns a child's pid and its code when one has ended, 0 when none
has, and -1 when there is no child at all. Before this milestone the
call blocked until a child ended and, asked for any child when there
was none, blocked forever. The shell collects its background children
that way, so they do not stay zombies, and on @tt{exit} it waits for
all of them to end.

@bold{A pipe holds 64 bytes.} The lesson runs the shell with its input
and output on pipes and reads the shell's output back, and this found
two limits that a shell lesson has to respect. A write of more than
@racket[K_PIPE_BYTES] to a pipe is refused, so the lesson writes the
script a line at a time. And the shell's output, read back through a
pipe, has to stay under those 64 bytes until the lesson reads it: a
shell that said more would wait for the reader while the reader waited
for the shell. The script keeps its output small, and a shell that
runs under a pipe for long needs a reader at the other end.

The thirteenth program (@filepath{unix/examples/user_hello.c}) runs
the shell on a pipe with a six-line script: @tt{cd /tmp},
@tt{mkdir d}, a quoted @tt{echo} to a file in the new directory,
@tt{cat} of that file, a pipeline of two programs, a background job,
and @tt{exit}. The parent reads the shell's output back, then checks
the two files the script made and the shell's exit code, with one bit
per fact:

@verbatim{
[shell] cd, a file, a pipeline and a background job
[unix  ] user reports 63
[unix  ] kmain: process 1 gone with code 13
}

The bits: 1 the quoted word reached the file with both its spaces, 2
the pipeline's output came back, 4 there were seven prompts (one per
line of the script), 8 the file @tt{d/out.txt} holds the 13 bytes
written to it, 16 the background job wrote its file, 32 the shell
exited with 0.

@itemize[
 @item{@bold{What a reader should take away.} A shell is a program like
  any other, built from @tt{fork}, @tt{dup2} and @tt{exec}: the
  operators of a line are a plan for descriptors, and the built-in
  commands are the ones that must run in the shell's own process.}
 @item{@bold{What is not here yet.} A job of at most three programs, 16
  words and 128 bytes; no variables, no globbing, no quoting of
  operators, no @tt{>>}, no parentheses; a background job is collected
  before the next prompt or at exit, not when it ends; the shell does
  not report a background job's end; no @tt{kill}, no @tt{wait} for a
  given job.}
]

@section[#:tag "guide-unix-stat"]{Bellows: @tt{ls}, @tt{stat} and a heap}

Two things every Unix program takes for granted were missing after the
shell: a way to ask what a path names without opening it, and a way to
allocate memory. Milestone 14 adds both, and a program that uses them,
@filepath{unix/examples/ls.c}, the first program in @tt{/bin} that is
not a lesson.

@bold{What a path names.} @racket[k_file_stat] resolves the path once
(@racket[k_vfs_lookup]) and gives the vnode's kind and, for a file, its
size; @racket[K_SYS_STAT] copies the two words into the program
(@racket[k_user_out], so a page shared with a forked copy is copied
first). The POSIX @racket[stat] fills a @racket[struct stat] with
@racket[st_mode] and @racket[st_size] alone. The kinds are the kernel's
numbers, not Unix's (@racket[S_IFCHR] 1, @racket[S_IFREG] 2,
@racket[S_IFDIR] 3, the @racket[k_vnode_kind] values): a program
compares @racket[st_mode] with one of them, and that is all it can do
with it. There is no owner, no times and no permissions, because
nothing in Bellows has them; a buffer of zeros would say more than is
true.

@bold{Listing a directory the POSIX way.} The file layer already
answers a read on a directory with one name at a time
(@secref["guide-unix-dir"]); @filepath{unix/compat/posix/dirent.h}
puts the POSIX shape on it: @racket[opendir] opens the path, checks
with @racket[stat] that it is a directory and keeps the descriptor in
a @racket[DIR]; @racket[readdir] is one read into the record's
@racket[d_name] and returns the record, or NULL at the end;
@racket[closedir] closes the descriptor and frees the record. A
@racket[DIR] record is static (there are @racket[DIRS_MAX] 2 of them),
which is the price of a layer made of headers: it has no heap to
allocate from until this milestone gives the program one.

@bold{A heap over @tt{sbrk}.} @filepath{unix/compat/posix/stdlib.h} is
@racket[malloc], @racket[free], @racket[calloc] and @racket[realloc]
on the pages @racket[sbrk] maps (@secref["guide-unix-shell"]). Every
block, free or in use, starts with a header of two words: its size in
bytes (the header included, a multiple of 8, so the byte after it is
as aligned as the one before) and, while it is free, the next free
block. The free list is not sorted: @racket[free] puts the block at
its head, so the block freed last is the one given next, which is what
the lesson checks. @racket[malloc] takes the first block that fits,
splits it when the rest could hold a block of its own, and only when
nothing fits asks @racket[sbrk] for what was asked, rounded up to a
page. @racket[realloc] allocates, copies what fits and frees the old
block; @racket[calloc] zeroes.

@bold{ls.} The program takes a directory (the working directory
without an argument), lists it one name at a time and asks @tt{stat}
for the path made of the directory and the name: a directory prints
with @tt{/} after it, a file with its size, a device with the name
alone. The order is the file system's, as the first @tt{ls} programs
sorted nothing; a sorted @tt{ls} needs the heap this milestone adds
and a place to keep the names.

The fourteenth program (@filepath{unix/examples/user_hello.c}) checks
it with one bit per fact: @tt{/bin/echo} is a file with bytes (1),
@tt{/} is a directory (2), @tt{/dev/console} is a device (4), a path
that is not there is -1 and writes nothing (8), a directory made and
listed has the one file put in it (16), a block freed is the one
@racket[malloc] gives next (32), @racket[calloc] gives zeros (64),
@racket[realloc] keeps the bytes (128), @tt{ls} through a pipe names the
file with its size (256), and the heap grew to hold it all (512):

@verbatim{
[stat] a file, a directory, a device, a listing, a heap
[unix  ] user reports 1023
[unix  ] kmain: process 1 gone with code 14
}

The first run of the lesson found a trap of the lesson program itself:
it is spawned with no descriptors 0, 1 and 2, so the first file it
opens is 0 and a pipe it makes may be on 1 and 2. The child that
@racket[exec]s @tt{ls} with the pipe's write end on descriptor 1
closed the read end after the @racket[dup2], and when the read end was
on 1 that closed the write end just put there. The child now closes
each end only when it is not 1, which is what a shell should do too
(@secref["guide-unix-shell2"]).

@itemize[
 @item{@bold{What a reader should take away.} @tt{stat} is a lookup
  without an open: the file system answers the same walk, and the
  kernel copies the answer. A heap is a program's own bookkeeping over
  the one call the kernel makes about memory, @tt{sbrk}: the kernel
  never sees a block.}
 @item{@bold{What is not here yet.} No @racket{st_ino}, owner, times or
 permissions; @tt{ls} prints no long form and sorts nothing; two free
 blocks next to each other are not merged and the heap never shrinks;
  a @racket[DIR] record is one of two static records; a program of
  several source files would see a different free list and a different
  set of @racket[DIR] records in each (the headers keep state).}
]

@section[#:tag "guide-unix-blk"]{Bellows: a disk}

Every file so far lived in memory: the ROM image in place, the RAM file
system in pages. Milestone 15 adds the one thing a system keeps when the
power goes: a disk, as a block device the kernel can read and write one
sector at a time. The disk is QEMU's (@tt{-drive} and @tt{-device
virtio-blk-device}), the driver is @filepath{unix/kernel/k_virtio_blk.c},
and the disk shows as the file @tt{/dev/vblk}. The driver is what this
milestone adds; the file system on the disk is the next one
(@secref["guide-unix-diskfs"]), and a program can also read and write
the disk's bytes by position, which is what a file system does under the
hood.

@bold{The bus, the queue, the device.} virtio is the way a virtual
machine gives a guest its devices: a few registers in memory (the
virtio-mmio transport, version 2) and rings in memory through which the
driver hands the device buffers and the device hands them back. The
board says where the devices are (@racket[hal_board_virtio_mmio],
@filepath{unix/boards/virt/board.c}: 32 regions of 0x200 bytes, a device
answering the word @tt{"virt"} at its first register and its type at the
eighth; a region with no device answers 0). The driver walks them and
takes the first block device. The initialization is the same for every
virtio device: reset, acknowledge the device, take the one feature the
driver wants (the version 1 interface; nothing else, so no indirect
descriptors, no event indices), set @tt{FEATURES\_OK} and read it back,
then give the device the queue's three parts by physical address (a
kernel address with bit 31 cleared, @secref["guide-unix-m3"]) and set
@tt{DRIVER\_OK}.

A split queue has a descriptor table (16 bytes each: an address, a
length, flags and the next descriptor of a chain), a ring the driver
fills with chain heads (@racket[avail]) and a ring the device fills with
the chains it used (@racket[used]). A block request is a chain of three:
the 16-byte request header (a type, a reserved word, the sector number),
the 512 bytes of the sector and a status byte the device writes. The
driver fills the chain, publishes its head in the available ring, orders
its writes with a barrier (@tt{dmb}) and notifies the device (one
register); then it waits by reading the used ring's index until the
device changes it, orders its reads, and reads the status byte. That is
polling, and it is the one shortcut of the driver: the device raises an
interrupt when it uses a buffer, and a driver with nothing else to do
would sleep until it; here the interrupt line is never enabled at the
controller, so it stops there.

@bold{The block layer.} @filepath{unix/kernel/k_blk.c} is what the rest
of the kernel sees: a table of block devices, each a name, a sector
count and two functions that move one sector. The layer knows nothing of
virtio, and the next driver (an SD card on a real board, the way
@secref["guide-unix-dir"] knows nothing of which pages a file is in)
will register itself the same way. The layer also makes the device a
vnode of a new kind, @racket[K_VNODE_BLK], listed under @tt{/dev} next
to the character devices and readable and writable by byte position
like a file: a read at a position that is not a multiple of 512 reads
the sector it is in and copies the part asked for; a write of a few
bytes in a sector reads the sector, changes those bytes and writes the
sector back, so the rest of the sector stays. A block request runs with
interrupts masked, since the sector buffer is one for the whole kernel:
the simple answer for a device that answers in microseconds, and the
wrong one for a disk that takes milliseconds (which needs a wait queue
and an interrupt).

@bold{The position: lseek.} A program could only read a file from its
start until now. @racket[K_SYS_LSEEK] sets a description's position from
the start, the current position or the end (@racket[SEEK_SET],
@racket[SEEK_CUR], @racket[SEEK_END]; @racket[k_file_lseek]) and returns
it; a position past the end is kept, one before the start is refused, and
a thing with no position (a pipe, a character device, a directory)
answers -1. @racket[stat] on a block device answers @racket[S_IFBLK] (the
fourth kind, 4) and its size in bytes, which is what @tt{ls} shows as a
name alone, as it does a character device.

The fifteenth program (@filepath{unix/examples/user_hello.c}) checks it
with one bit per fact: @tt{stat} says a block device of the disk's size
(1, 2), the first read sees the magic the build wrote into sector 0 (4),
@tt{/dev} lists @tt{vblk} (8), a write in one of the last sectors and a
read back at an offset in it agree (16), a write that starts three bytes
before a sector's end lands in two sectors (32), a write in the middle
of a sector leaves the rest of it as it was (64), the end is the disk's
size and a read there finds it (128), a position before the start and a
position on a pipe are refused (256), and a second descriptor of the
same disk starts at the magic and sees what the first one wrote (512).
The lesson's writes go to the last sectors of the disk, which the file
system's image leaves alone:

@verbatim{
[unix  ] blk: virtio-blk at /dev/vblk, 2048 sectors of 512 bytes (1024 KiB)
[disk] a block device: seek, a partial sector, two descriptors
[unix  ] user reports 1023
[unix  ] kmain: process 1 gone with code 15
}

@itemize[
 @item{@bold{What a reader should take away.} A driver is three things
  in one file: how to talk to the bus (registers, initialization, a
  queue), what the bytes of the device mean (a request header, a status
  byte), and what the kernel wants from it (one sector in, one sector
  out). The block layer is the seam between the two: a file system asks
  for sectors and never knows the device.}
 @item{@bold{What is not here yet.} One request at a time, by polling; no
  interrupt and no wait queue for a disk; no cache of sectors, so the
  file system on it (@secref["guide-unix-diskfs"]) reads the same sector
  many times; the legacy (version 1) virtio
  interface is refused, and QEMU's @tt{virt} machine offers it by default
  (@tt{-global virtio-mmio.force-legacy=false} in @filepath{tools/build.rkt});
  no device tree, so the driver walks the 32 regions; no @tt{ioctl}, so
  a program cannot ask the disk its geometry except through @tt{stat}.}
]

@section[#:tag "guide-unix-diskfs"]{Bellows: a file system on the disk}

The disk of milestone 15 is a file with a position; this milestone puts
a file system on it, @filepath{unix/kernel/k_diskfs.c}, mounted at
@tt{/disk}. It is the first tree here whose files are still there when
the board comes back: what a program writes goes through the block layer
to the disk, and the next boot reads it. The build tool makes the disk
image with the same format (@racket[build-disk] in
@filepath{tools/build.rkt}: a superblock, the bitmap, the inode table,
@tt{/motd} and @tt{/etc/version}), so the format is a contract between
two programs in two languages, and the lesson reads what Racket wrote
with the kernel's C code.

@bold{The format.} A disk of @racket[K_BLK_SECTOR]-byte blocks has four
kinds of them, in this order: the superblock (block 0: the magic
@tt{BELLOWS-FS1}, a version, the number of blocks, of inodes, where the
data starts, which inode is the root, and the blocks of the bitmap and the
inode table), the block bitmap (block 1: one bit per block, set when
used), the inode table (blocks 2 and 3: 32 inodes of 32 bytes) and the
data (from block 4). An inode is what a file is: a type (free,
directory, file), a link count, a size in bytes, five block numbers and
one more block number, the @emph{indirect} block, which holds 128 block
numbers of its own. A file is its size in bytes across its blocks, the
first five by number and the rest through the indirect block, so a file
is at most @racket[K_DISKFS_MAX_FILE] bytes (68096: 133 blocks); a block
number 0 where the file has no block is a hole and reads as zeros. A
directory is whole blocks of 20-byte entries, a name of 16 bytes and an
inode number, 25 to a block, in its direct blocks alone (125 entries at
most), and its size is always a whole number of blocks.

@bold{The file system as a VFS citizen.} @racket[k_diskfs_mount] reads
the superblock, checks that it describes a disk this code can mount (the
bitmap covers the disk, the table holds the inodes, the disk is as large
as the superblock says), reads the bitmap and registers itself with the
mount table (@racket[k_vfs_mount]); from then on the path walk is the one
of @secref["guide-unix-mkdir"]: the kernel hands the file system the
clean path below @tt{/disk} and the file system answers with a vnode
whose @racket[fs_data] is the inode number. The functions it answers are
the ones the RAM file system answers (@filepath{unix/kernel/k_ramfs.c},
the template for this file), and each of them is the same walk through
inodes and directory entries, with the difference that every inode and
every block is read from the disk when it is needed and written back when
it changes.

@bold{Blocks in, blocks out.} A write grows a file block by block: every
block the write touches is taken before a byte is copied (so a disk that
fills up leaves the file as it was), the inode is written once the
blocks are known to be taken, the indirect block after that, and then the
bytes are copied, a whole block written from the buffer and a partial one
read, changed and written back. A block is taken by @racket[alloc_block]:
the first clear bit in the bitmap from the first data block on, set and
written to the disk, then the block is filled with zeros, so a new file
never reads what another left in it. A read finds the block of a position
by its index in the file (five direct, then one read of the indirect
block), or a hole, and copies the part asked for.

@bold{What it does not do, on purpose.} No cache: every read and write
goes to the block device, and an inode is read from the disk each time it
is needed (the three buffers in memory are the bitmap, one block in
flight and the indirect block of the file being read or written). No
journal: a reset in the middle of a write can leave the bitmap saying a
block is used and no inode naming it, or the other way round, and the
next mount would not notice; the order of the writes above is chosen so
that the worse outcome is a lost block, never a block two files share.
Every operation runs with interrupts masked (@racket[hal_critical_enter]),
since two processes interleaving a read-modify-write of the same block
would lose one of their writes, and the block device is polled, so the
disk needs no interrupt. One indirect block and five direct blocks per
file, one directory block per 25 entries, 32 inodes, and the image is 1
MiB under QEMU.

The sixteenth program (@filepath{unix/examples/user_hello.c}) checks it
with one bit per fact: @tt{/disk} is a directory (1), @tt{/motd} has the
size the build tool gave it (2) and the bytes (4), a directory made, a
file created in it and grown to 600 bytes by five writes has its size
(8), a read across the boundary of two writes gives both letters and the
end of the file is where the size says (16), the directory lists the file
(32), a file unlinked and made again under the same name reads only the
new bytes (64), a directory with a file in it is not removed (128) and an
empty one is (256), a file of seven blocks (five direct, two through the
indirect block) reads across the end of the fifth block (512) and deep in
the indirect block (1024), what the build tool wrote to @tt{/etc/version}
is read by the kernel's code (2048), and a write past the largest file is
refused and leaves the file as it was (4096). The test then looks at the
image file itself (@racket[disk-image-has?] in @filepath{tools/build.rkt})
for the entries the lesson made, which proves the bytes reached the disk
and not only the kernel's memory:

@verbatim{
[unix  ] disk: bellows fs at /disk, 2048 blocks, 32 inodes
dir /disk/d1:  f.txt
[diskfs] a file system on the disk: files that outlive the board
[unix  ] user reports 8191
[unix  ] kmain: process 1 gone with code 16
}

@itemize[
 @item{@bold{What a reader should take away.} A file system is three
  tables on the disk (what is free, what a file is, where its bytes are)
  and the walks over them; the virtual file system is what lets this one
  sit next to a ROM image and a RAM file system without the rest of the
  kernel knowing which is which. The indirect block is the whole idea of
  a Unix inode's addresses in miniature.}
 @item{@bold{What is not here yet.} No cache of the file system's own
  tables (what is free, what a file is, where its bytes are: they are read
  from the disk on every open; a file's bytes are cached,
  @secref["guide-unix-cache"]), and every write waits for the disk; no
  journal or consistency check at mount; no
  metadata (owner, times, permissions), no
  @tt{.} and @tt{..} on the disk; a file is at most 68096 bytes and a
  directory 125 entries; one file system on one disk.}
]

@section[#:tag "guide-unix-disk-exec"]{Bellows: a program on the disk}

A program was a file in the ROM image, and the loader
(@secref["guide-unix-m6"]) read its bytes where they lay: the image is
linked into the kernel and a vnode points into it. That is true of that
one file system alone. A file on the RAM file system or on the disk
(@secref["guide-unix-diskfs"]) has no address where all its bytes are,
and until now the kernel refused to exec one. This milestone makes the
loader read a program the way a program reads any file: through the
vnode.

@bold{Two ways to get the bytes.} @racket[k_elf_load] keeps its
contract for an image in memory: the headers are read from the pointer
and every segment is handed to the caller with its bytes in place. The
new @racket[k_elf_load_file] takes a reader (the same contract as a
vnode's read function) and the file's size: it reads the headers into
one page of the arena, checks them as before (@racket[k_elf_check]), and
hands every segment to the caller with its @emph{place in the file}
instead of its bytes. The segment callback in
@filepath{unix/kernel/k_proc.c} then maps the pages of the segment as
before and, instead of one memcpy, reads the segment's bytes from the
file into each page through the vnode. The check that a file is a
program at all (@racket[k_elf_check] or @racket[k_elf_check_file]) runs
before the old image of an exec is released, so a failed exec still
leaves the calling program running.

The seventeenth program (@filepath{unix/examples/user_hello.c}) copies
@tt{/bin/echo} to @tt{/disk/echo} one buffer at a time (1: the copy has
the size of the original, 2: its first bytes are the ELF magic), makes
the console its fd 1 as the shell does, and execs the copy with an
argument vector. What runs is the copy: the kernel names the process
after it, and the program prints its argument. The test then looks for
@tt{echo} in the image file (@racket[disk-image-has?]), so the program is
on the disk, not only in the kernel's memory:

@verbatim{
[unix  ] user reports 3
[unix  ] proc 1 (echo): exec 4508 bytes from /disk/echo with 2 arguments
from the disk
}

@itemize[
 @item{@bold{What a reader should take away.} A loader has two halves:
  what the file says (the headers, checked once) and where the bytes are
  (a pointer, or a place in a file). Separating them is what lets the
  same loader serve a ROM image, a RAM file system and a disk.}
 @item{@bold{What is not here yet.} No page of a program is shared
  between processes or kept from a second run (a text page is a copy,
  not a mapping of the file; a program could be loaded the way
  @secref["guide-unix-mmap-file"] maps a file, with the pages read at
  the fault); a program is read a buffer at a time, with
  no read-ahead. The shell's search for programs is in
  @secref["guide-unix-env"].}
]

@section[#:tag "guide-unix-env"]{Bellows: the environment}

A program knew its name and its arguments and nothing else about who
asked for it. Unix gives a program one more thing, the @emph{environment}:
an array of strings @tt{NAME=value}, ending in a NULL, which the shell
keeps and hands to every program it starts. The kernel does not look
inside the strings; it carries them, and that is the whole of the
mechanism.

@bold{Three arrays on the stack.} @racket[k_proc_execve] reads the
strings whose addresses the caller's @racket[argv] and @racket[envp]
arrays hold out of the old image, before the table is released, into
kernel memory (@racket[strings_in], up to @racket[K_PROC_ARG_MAX] and
@racket[K_PROC_ENV_MAX] strings of @racket[K_PROC_ARG_BYTES] bytes). It
writes them onto the new stack, each array under its strings
(@racket[strings_on_stack]), and starts the program with the count in
r0, the arguments' array in r1 and the environment's in r2. A program
keeps r2 in @racket[environ] (@tt{unistd.h}): there is no C runtime here
to do it, so @racket[user_main] does. @racket[getenv] walks that array
and returns the text after the @tt{=}; @racket[execv] is
@racket[execve] with the program's own environment.

@bold{The shell keeps one.} @filepath{unix/examples/sh.c} has a table
of @racket[ENV_MAX] strings, rebuilt into the array it passes to every
@racket[execve]. A command of the form @tt{NAME=value} (with or without
@tt{export}) sets one; a @tt{$NAME} in a line is replaced by its value
before the line is cut into words; and a program with no @tt{/} in its
name is looked up in every directory of @tt{PATH} (the first one that
holds a regular file of that name wins; @tt{/bin:/disk} when
@tt{PATH} is not set), so @tt{echo} finds a copy on the disk.

The eighteenth program (@filepath{unix/examples/user_hello.c}) makes
an environment of two strings, keeps it in @racket[environ] (1:
@racket[getenv] finds @tt{HOME}, 20: a name that is not set gives
NULL),
then execs @tt{/bin/env}, a program that writes what it was given:

@verbatim{
[unix  ] user reports 21
[unix  ] proc 1 (env): exec 4480 bytes from /bin/env with 1 arguments
HOME=/disk
LESSON=18
}

@itemize[
 @item{@bold{What a reader should take away.} The environment is a
  convention between programs, carried by the kernel as opaque strings
  on the stack, next to the arguments. Nothing in the kernel knows
  @tt{PATH}; the shell does.}
 @item{@bold{What is not here yet.} A name set before a program
  (@tt{NAME=value prog}) is the shell's, not that job's alone;
  @tt{$NAME} is expanded inside quotes too; there is no @tt{unset},
  @tt{set} or @tt{export -n}; @racket[environ] is what the program was
  given, not what it has set since (there is no @racket[setenv]).}
]

@section[#:tag "guide-unix-links"]{Bellows: names of a file}

A file on the disk has had one name since the file system was made
(@secref["guide-unix-diskfs"]): the inode number in one directory entry,
and a count of links in the inode that was always 1. This milestone uses
the count: @racket[link] makes a second entry naming the same inode,
@racket[rename] moves an entry, and a file is gone when its last name
is.

@bold{What a name is.} A directory entry is twenty bytes: a name and an
inode number. Nothing in the inode says where it is; only the entries
that name it do. So a second name (@racket[link]) is a second entry
with the same number and one more in the inode's count
(@racket[diskfs_link]: the entry goes in first, then the count is
written), and removing a name is a count less, the blocks given back
only at the last one (@racket[unlink_inode], which @racket[remove] did
already). The count is what tells the two apart: the file system cannot
know whether another entry names an inode, so it trusts the number.

@bold{Moving a name.} @racket[rename] moves the entry: what the new name
named is removed first (a file, or an empty directory when the old is a
directory too), then the new entry goes in and the old one goes
(@racket[diskfs_rename]). The inode is not touched, which is why a
descriptor opened before the rename reads on after it: it holds the
file, not the name. Two refusals are a directory moved into itself (the
new name inside the old directory: a loop) and a rename across two
file systems (@racket[k_vfs_rename] checks that both paths are in one
mount, as @racket[k_vfs_link] does; the kernel would have to copy, and
a copy is not a rename). The RAM file system renames the same way
(@racket[ramfs_rename]: an entry keeps its pages and gets a new parent
and name) and has no links: an entry there is the file.

@bold{The order of writes.} The disk has no journal: a write that stops
half way leaves what it wrote. So every step that loses something
comes after the step that keeps it: a link's entry before its count, a
rename's new entry before the old one's removal. The worst case is a
file under two names, never a file under none.

The nineteenth program (@filepath{unix/examples/user_hello.c}) makes a
file, renames it with a descriptor open across the rename, links it,
removes one name, renames over another file and asks for the three
refusals; one bit per check:

@verbatim{
[unix  ] user reports 1023
}

@itemize[
 @item{@bold{What a reader should take away.} A file is an inode; a
  name is a directory entry naming it. Everything in this section
  follows from that, in every Unix file system.}
 @item{@bold{What is not here yet.} No symbolic links (a name holding a
  path, which the walk follows); no consistency check after a crash
  (a count that does not match the entries is trusted); the RAM file
  system has no links; the shell's @tt{mv} takes two names only (no
  directory target). A name is not removed under an open descriptor
  (@racket[unlink] refuses it, and @racket[k_file_rename] refuses a
  rename whose new name is an open file), because Bellows has no
  ``unlinked but open'' file: an inode is given back at once.}
]

@section[#:tag "guide-unix-mmap-file"]{Bellows: a file in memory}

@tt{mmap} of a file is the one call that makes the address space and the
file system meet: a range of the program's addresses is the file's bytes,
and a store through the pointer is a write to the file. Milestone 20
adds it to Bellows with the two mappings POSIX has, and without the one
thing every production system puts between them.

@bold{The record, not the pages.} A mapping is a record in the address
space (@racket[k_space], four of them, @racket[K_SPACE_FMAPS]): a copy of
the file's vnode, where the pages go, how many, which byte of the file
is the first, and whether it is shared. The system call
(@racket[K_SYS_MMAPFILE]) reserves the range and maps nothing. A page is
mapped at its first touch: the fault handler finds the record
(@racket[fmap_at]), reads that page of the file through the vnode into a
new page (@racket[fmap_fill]), and maps it. So a program that maps a
large file and reads ten bytes pays for one page, and the kernel never
copies what the program does not touch.

@bold{Private and shared.} A shared mapping's pages are mapped writable,
and what the program wrote goes back to the file at @tt{munmap}
(@racket[space_unmap]) and when the space is released (@racket[fmaps_release]:
at exit, and at @tt{exec}), page by page through the vnode's write
(@racket[fmap_writeback]). A private mapping is a shared one mapped
read-only: the first store faults, and the fault is the same fault fork
has (@secref["guide-unix-cow"]), so the page is copied for the writer and
the file is never touched (@racket[cow_page] with one table left makes the
page the writer's own). Private cost nothing beyond the shared case.

@bold{The three simplifications.} (1) The page a fault maps is the page
cache's page (@secref["guide-unix-cache"]), so a descriptor's write and a
mapping's read are one page; a shared page goes back whole even if it was
not written. (2) The write-back covers what the file had when it was
mapped: a page past the end of the file reads as zero and is not written
(@racket[fmap_bytes]), and a shared mapping does not make the file
longer. (3) A record holds a copy of the vnode, not an open descriptor:
closing the descriptor does not end the mapping, and the mapping does
not keep the file. If the last name of the file is removed while it is
mapped, the inode may be given out again, and the write-back lands in
whatever file holds that number then. Bellows has no ``unlinked but
open'' file (@secref["guide-unix-links"]), so this is the honest limit.

@bold{What fork does to a mapping.} The record is copied with the rest of
the space's bookkeeping (the break, where the next mapping and the next
thread stack go), and the pages are shared as every page of a fork is,
read-only in both. So a shared mapping is private after a fork: the
child's stores are copies, and only the parent's go back to the file.
This is the one place Bellows is narrower than POSIX, which keeps a
shared mapping shared between parent and child.

The twentieth program (@filepath{unix/examples/user_hello.c}) writes ten
bytes to a file, maps them shared, reads them through the mapping,
changes the first byte, and reads the file back after @tt{munmap}: the
change is there. A private mapping's change is not. A page past the
end reads as zero. The mapping is touched after its descriptor is
closed. The fifth mapping of the space is refused, and accepted after
one is unmapped; an offset that is not a multiple of the page size is
refused. One bit per check:

@verbatim{
[unix  ] proc 1 (user_hello): maps 1 pages of mapped20 at 0x30000000, shared
[unix  ] proc 1 (user_hello): page 0 of the file at 0x30000000
[unix  ] proc 1 (user_hello): unmapped mapped20, 1 pages written back
[unix  ] user reports 255
}

@itemize[
 @item{@bold{What a reader should take away.} A mapping is a record;
  the pages are made on demand at the fault, and the fault handler is
  the only code that runs between the two. Private versus shared is
  one bit: whether the page is mapped writable, or left to copy on
  write.}
 @item{@bold{What is not here yet.} No @tt{MAP_FIXED}, no @tt{msync},
  no protection bits (a private mapping is read and write), no shared
  mapping across a fork, no mapping of a device.}
]

@section[#:tag "guide-unix-futex"]{Bellows: the futex, a mutex and a condition variable}

Two threads of one process share everything, including the variables
they both write. The kernel preempts a thread after its slice
(@secref["guide-unix-m8"]), so a thread can be stopped between the read
of a variable and the write back of the new value, and the other thread's
update is lost. Milestone 21 gives the program the one primitive every
production kernel gives it for this, and nothing more: the futex.

@bold{What the kernel does, and does not do.} A futex is a 4-byte word in
the program's memory. @racket[K_SYS_FUTEX_WAIT] compares the word with a
value the caller saw, and sleeps the caller unless they differ (then -1
at once: what the caller saw is gone). @racket[K_SYS_FUTEX_WAKE] wakes
up to @racket[n] processes sleeping on that address in the caller's
address space. The kernel does not know what the word means: not a
lock, not a condition, just a word. The comparison and the sleep happen
with interrupts masked, so a wake cannot land between them and be lost.
A waiter is restarted rather than resumed (the rule of
@secref["guide-unix-wait"]), and its call is made again: the kernel
keeps a flag that says the restart is the answer of a wake
(@racket[futex_woken]), so the restarted call answers 0 without looking
at the word, which another thread may have changed again since.

@bold{A mutex.} @tt{pthread_mutex_lock} takes the word with one atomic
exchange (the other threads cannot interleave with it) and, when the word
was taken, waits on it with the value it saw; woken, it tries the
exchange again. @tt{pthread_mutex_unlock} puts 0 and wakes one waiter.
The mutex lives in the program's memory: no kernel object, no limit on
how many, and the fast path (the word free) is one instruction and no
system call. This is how Linux does it, which is why a futex is
``fast userspace mutexes''.

@bold{A condition variable.} A counter, and a waiter that remembers the
counter, frees the mutex and waits for the counter to change. A signal
moves the counter and wakes one waiter; a broadcast moves it and wakes
every one. The order (remember, free the mutex, wait) has a window: a
signal between the free and the wait changes the word, the kernel
answers -1, and the waiter goes on as if woken, so no signal is lost.
The wake says nothing about the condition: another waiter may have
taken what the signal announced, so the waiter always loops around its
own condition with the mutex held, as POSIX asks.

The twenty-first program (@filepath{unix/examples/user_hello.c}) runs two
threads that each add one fifty times to a counter, with a yield between
the read and the write so the other thread runs in that window. Without
the mutex updates are lost (fewer than 100 adds land); with it the count
is 100. A consumer thread waits on a condition until the program sets a
value and signals; the consumer sees the value. A futex wait on a word
that does not hold the expected value answers -1 at once, and a wake
with no waiter wakes nobody. One bit per check:

@verbatim{
[unix  ] proc 2 (user_hello): futex wake at 0x1045ec: 1 woken
[unix  ] user reports 31
}

@itemize[
 @item{@bold{What a reader should take away.} The kernel's part in
  synchronization is tiny on purpose: compare a word and sleep, or wake.
  Everything with a meaning (a lock, a condition) is built in the
  program over that, in its own memory, and costs nothing when there is
  no contention.}
 @item{@bold{What is not here yet.} No priority inheritance (a thread
  holding a mutex is preempted like any other), no timed lock or wait,
  no recursive mutexes, no process-shared mutex (a futex address is in
  one address space: a mutex in a file mapped shared by two processes
  wakes nobody). Thread-local storage is one page per thread
  (@secref["guide-unix-errno"]), not a compiler @tt{__thread}.}
]

@section[#:tag "guide-unix-cache"]{Bellows: the page cache}

A program was read from the disk every time it ran, a second process
mapping a file read the pages the first had just read, and a descriptor
and a mapping of one file were two copies: what one wrote the other did
not see until the mapping was unmapped. Milestone 22 keeps one copy of a
file's page for everyone: the page cache
(@filepath{unix/kernel/k_cache.h}).

@bold{What a page is kept as.} @racket[K_CACHE_PAGES] records, each with
the file a page belongs to and the page. A file is named by its read
function and the file system's own handle (@racket[fs_data]: the inode
number on the disk, the node in the RAM file system), the same pair the
file layer uses to know whether a file is open. The page is an arena
page (@secref["guide-unix-cow"]), and the cache holds one reference to
it: a mapping that maps it holds another, which is what keeps it from
being pushed out under a mapping.

@bold{Read on a miss, write through.} @racket[k_cache_page] reads the
whole page in through the vnode when it is not there (zero past the end
of the file) and gives the caller one more reference;
@racket[k_cache_read] copies out of it. @racket[k_cache_write] writes
through the vnode first and then into the cached page, if there is one:
a page is never dirty in the cache, so nothing is lost that the file did
not get, and a read that follows a write sees the write. The one place a
page is changed without the vnode is a shared mapping, and that is
written back whole at @racket[munmap] as before
(@secref["guide-unix-mmap-file"]): since the mapping maps the cache's
own page, the write-back and the cache agree.

@bold{Who goes out.} When the cache is full a page nobody maps (one
reference: the cache's) is given back, round robin from the last place
found. A page every mapping holds has to stay, and if all of them do the
caller reads through the vnode without the cache
(@racket[k_cache_page] answers 0, and @racket[k_file_read] and
@racket[fmap_fill] fall back). A file made empty or removed drops its
pages (@racket[k_cache_drop]): the inode number may be the next file's,
and the next file must not start with the old one's pages.

@bold{Three readers, one page.} A read through a descriptor
(@racket[k_file_read]), the program loader (@racket[read_file_bytes] in
@racket[k_proc.c]) and a mapping's page fault (@racket[fmap_fill]) all
take the same page. A ROM file, whose bytes are in place in the image, is
not cached: there is nothing to save a copy of.

The twenty-second program (@filepath{unix/examples/user_hello.c}) maps
two pages of a three-page file shared, writes through the descriptor at
one offset and reads it back through the mapping, writes through the
mapping and reads it back through the descriptor, checks the whole file
through a new descriptor, makes the file empty and checks it starts over,
and reads two files of sixteen pages each, more than the cache holds, with
the same bytes before and after pages were pushed out. One bit per check:

@verbatim{
[unix  ] proc 4 (user_hello): unmapped page22, 2 pages written back
[unix  ] user reports 63
[unix  ] cache: 67 pages read in, 1595 found, 29 pushed out
}

@itemize[
 @item{@bold{What a reader should take away.} The cache is what makes a
  descriptor and a mapping one file: they are the same page. Its policy
  is the one that cannot lose data (write through), at the price that a
  write still waits for the disk.}
 @item{@bold{What is not here yet.} No write-back cache (dirty pages
  written later), no read-ahead, no LRU list (a round-robin search), no
  cache of the file system's own tables (the inode and the block map
  are read from the disk on every open), no @tt{msync}, no way to pin or
  flush a file's pages, and no coherence for a file on two mounts.}
]

@section[#:tag "guide-unix-errno"]{Bellows: errno and the thread's own block}

A call that fails answered -1, and -1 meant every failure: a file that
is not there, a descriptor that is not open, a directory that exists.
POSIX tells them apart with one word of the program's own, errno, which
the call sets to a number before answering -1. Milestone 23 adds it,
and with it the thing POSIX asks for it: the word is per thread.

@bold{One word in the kernel, one per thread.} A kernel function that
is about to answer -1 says why in @racket[k_errno]
(@filepath{unix/kernel/k_errno.h}), the kernel's one word. One is enough:
a system call runs to its end with no other call between
(@secref["guide-unix-m8"]), so no two processes write it at once. When
the call returns (@racket[k_proc_call_result], at the one place every
call goes through) a result of -1 copies the word into the calling
thread's own block, and clears the kernel's; a result that is not -1
leaves the thread's errno alone, as POSIX asks. A failing function that
said nothing leaves @racket[EINVAL]: the call's arguments were refused.

@bold{The thread's own block.} errno has to be per thread, and a
@tt{static} word in a program is not: two threads share the program's
memory. So every thread gets a page of its own, mapped by the kernel
where only that thread's address space has it (@racket[K_PROC_TLS_VA],
the page under the process's stack, for the process; the page under a
thread's stack for a thread, mapped with the stack by
@racket[K_SYS_THREAD]), and r9 points at it from the thread's first
instruction (@racket[ctx_start], @racket[ctx_thread]; r9 is the AAPCS
platform register, and the programs are compiled with @tt{-ffixed-r9}
so the compiler never uses it for anything else). The kernel finds the
word through the thread's record (@racket[tls]), never through the
register. A fork copies r9 with the other registers: the child's block
is the copy of the parent's, in the child's own table. An exec maps a
new block and points r9 at it: the new program starts with errno 0.

@bold{What the program sees.} @tt{errno.h} makes @racket[errno] the
word r9 points at (@tt{(*(int *)r9)}): no call, and an lvalue, so
@tt{errno = 0} works as in any C program. @racket[__errno_location] is
that address; @racket[strerror] and @racket[perror] give the text.

The twenty-third program (@filepath{unix/examples/user_hello.c}) fails
six ways and reads six numbers, sets errno itself and checks a call that
succeeds leaves it, starts a thread that fails with one reason while
the starting thread's errno is another, and prints the reason with
@racket[perror]. One bit per check:

@verbatim{
open /no/such/file: no such file or directory
[unix  ] user reports 255
}

@itemize[
 @item{@bold{What a reader should take away.} errno is two decisions:
  who writes the number (the kernel function that fails, in a word of
  the kernel's own) and where the program reads it (a page per thread,
  found through a register that survives every switch). The second is
  thread-local storage in its smallest form.}
 @item{@bold{What is not here yet.} No @tt{__thread} variables (the
  compiler's TLS would need the ABI's thread-pointer conventions and a
  block per module), no errno from the HAL's own failures (a fault
  ends the process), no @racket{EINTR} (no call is interrupted: a signal
  is delivered after the call answers), and the number for a failure
  the kernel did not name is @racket[EINVAL].}
]

@section[#:tag "guide-unix-size"]{Bellows: a file's size}

A file could only be made empty, by an open with @racket[O_TRUNC].
Milestone 24 gives the two POSIX calls that set a size:
@racket[ftruncate] on a descriptor open for writing, @racket[truncate]
by path.

@bold{What a cut is, in the file system.} The vnode's truncate takes
the size now (@racket[k_vfs_truncate_fn]): the file system keeps the
blocks the first @racket[size] bytes are in and frees the rest (the
direct blocks past the cut, the indirect entries past it, and the
indirect block itself once none is left; the RAM file system does the
same with its pages). The last block that stays is zeroed past the
size, so a file made longer again reads zero there, not what an older
file left in a block the allocator zeroed (@racket[alloc_block]) and
this cut would otherwise have kept. An open with @racket[O_TRUNC] is
the same call with 0.

@bold{What a cut is, above the file system.} Three things hold the old
size, and each is told (@racket[k_file_truncate]): the description the
call was made through, every other open description of the file (each
holds a copy of the vnode, found by the file's identity as
@racket[file_is_open] finds it), and the page cache
(@secref["guide-unix-cache"]), whose pages of the file are dropped:
the ones past the end would answer a read with bytes the file no longer
has. A page a shared mapping still holds is the mapping's and is
written back at @racket[munmap] as before, which can make the file
longer again: a mapping is not told of a cut.

@bold{fsync.} There is nothing to push: every write reached the disk
before the write answered (the cache is written through). So
@racket[fsync] checks the descriptor and answers 0. It is here because
a program that expects the call should get its answer, not -1.

The twenty-fourth program (@filepath{unix/examples/user_hello.c}) cuts
a file of three pages to 5000 bytes, reads up to the end and past it,
reads through a descriptor opened before the cut, makes the file
longer at the end and checks the byte before the new bytes, cuts by
path, and checks @racket[fsync] and a refusal. One bit per check:

@verbatim{
[unix  ] user reports 127
}

@itemize[
 @item{@bold{What a reader should take away.} A cut is a free of blocks
  plus a size, and the hard part is everywhere the old size was
  cached: descriptions, pages, mappings.}
 @item{@bold{What is not here yet.} No hole in the middle (a seek past
  the end then a write is a longer file with the blocks in between
  allocated and zero), no @racket[fallocate], no size past
  @racket[K_DISKFS_MAX_FILE], and a mapping of a cut file is not told.}
]

@section[#:tag "guide-unix-timeout"]{Bellows: a time limit on waiting}

@racket[select] (@secref["guide-unix-shell"]) waited as long as it
took. A program that reads a pipe and must also do something else
needs to stop waiting: milestone 25 gives @racket[select_timeout]
(@filepath{unix/compat/posix/sys/select.h}), the same call with a
limit in ticks of the kernel (100 ms each; 0 is no limit).

@bold{The call has three words.} The trap carries a number and three
arguments (@racket[hal_user_syscall]), and @racket[select] uses all
three for @racket[nfds] and the two sets. The limit rides in the first
argument (@racket[K_SYS_SELECT] in @filepath{unix/examples/main.c}):
@racket[nfds] in its low 8 bits (@racket[K_FD_SET_MAX] is 32, so they
are never short), the limit in ticks above them. A syscall with a
fourth argument would need the trap to carry one more word through
every layer, for one call.

@bold{A blocked call with a limit.} @racket[k_proc_block] blocks until
@racket[k_proc_wake] names the process, and clears the tick a sleep
would end at. @racket[k_proc_block_until] keeps it (@racket[wake_tick]),
so the process counts as asleep: with nothing else to run the scheduler
stops the tick and starts it for the nearest wake
(@secref["guide-unix-tickless"]), which is now the limit of a call as
well as a sleep. When the tick comes, @racket[wake_sleepers] finds the
process blocked inside a call and does what @racket[k_proc_wake] does
for a woken one: the call is made again (@racket[hal_user_ctx_restart]),
with a flag that says the tick, not what it waited for, ended the
wait. The made-again call (@racket[k_file_select]) takes the flag
(@racket[k_proc_timed_out]) before it looks at the descriptors, so a
descriptor that became ready just as the limit ran out is still
answered as ready; it answers 0 only with nothing ready and the flag
set. A wake by a writer clears @racket[wake_tick], and the tick never
finds the process blocked a second time over the same wait.

The twenty-fifth program (@filepath{unix/examples/user_hello.c}) puts
a limit of one tick on a read end nobody writes and checks that the
call answers 0 with an empty set after at least one tick, that the
same call with a byte in the pipe answers 1 at once, that the call
answers 1 again after a time ran out (the flag is the call's once),
and that a write end nobody reads is ready at once, whatever the
limit: a write to it is answered, with -1. One bit per check:

@verbatim{
[unix  ] user reports 15
}

@itemize[
 @item{@bold{What a reader should take away.} A wait with a limit is two
  ways out of one block: the thing waited for, or the tick; whichever
  comes first makes the call again, and the call is told which.}
 @item{@bold{What is not here yet.} The limit is in ticks (100 ms), the
  shortest one tick, and there is no call that only looks; only
  @racket[select] has a limit (a read or a write on a pipe waits as
  long as it takes, as does @racket[futex_wait]); a POSIX
  @racket[struct timeval] is not here.}
]

@section[#:tag "guide-unix-detach"]{Bellows: a detached thread}

A thread (@secref["guide-unix-posix"]) was collected like a child:
its creator waited for it (@racket[pthread_join], a @racket[wait]),
and until then its slot was a zombie's. A thread that works on its own,
with nobody to answer to, is a detached thread: milestone 26 gives
@racket[pthread_detach] (@filepath{unix/compat/posix/pthread.h}),
@racket[K_SYS_DETACH] in the kernel, and @racket[pthread_self], the
thread's own id (a thread is a process, so @racket[getpid]).

@bold{Reaped as it ends.} Nothing changes while the thread runs. When
it ends (@racket[proc_exit]) its @racket[detached] flag is read after
the line that says it ended: @racket[k_proc_reap] runs there and then,
with no zombie between, so its block and stack pages go back at once
and its slot is free for the next thread. A parent blocked in a wait
for it is not woken: a wait never answers with a detached thread, and
one that is already waiting for it by id stays waiting, as POSIX says
it may.

@bold{A wait on a free slot.} The slot keeps the parent it had
(@racket[k_proc_reap] frees the state, the name and the space, not
the parent), and a wait by id that found the slot not a zombie used to
block: the case of a thread reaped as it ended was not there to
think about. Both waits (@racket[K_SYS_WAIT], @racket[K_SYS_WAITPID])
now answer -1 with ECHILD for a free slot, as for one that is not
the caller's child.

@bold{Who may detach.} Only the caller's own space: the thread is
looked up by id and must share the caller's page table, so a process
cannot detach a thread of another. The caller may be the thread
itself (@racket[pthread_detach](@racket[pthread_self]())), the usual
form. A process that is not a thread (the one that started the
threads) is EINVAL; an id with no thread here is ESRCH.

The twenty-sixth program (@filepath{unix/examples/user_hello.c})
detaches a thread that leaves a mark, waits for the mark, and finds
that @racket[pthread_join] answers -1 with ECHILD; asks to detach the
process itself (EINVAL) and a thread that is not there (ESRCH); and
starts a thread that detaches itself and finds it gone too. One bit
per check:

@verbatim{
[unix  ] user reports 62
}

@itemize[
 @item{@bold{What a reader should take away.} Detach moves the reap
  from the parent's wait to the thread's own exit; everything else
  about the thread is the same.}
 @item{@bold{What is not here yet.} No detached attribute at creation
  (a thread is detached by a call after it starts, which races with a
  thread that ends first: then the call finds a free slot and answers
  ESRCH), no @racket[pthread_cancel], no thread-local storage.}
]

@section[#:tag "guide-unix-append"]{Bellows: appending, and names that fit}

The shell wrote a file with @tt{>} and made it empty first, and a word
was a word. Milestone 27 adds three things a shell is expected to have:
@tt{>>}, which writes after what the file holds; @tt{*} and @tt{?} in a
word, which name every file that fits; and @tt{cat} with file names,
which the second needs.

@bold{Appending is the kernel's.} A shell could open the file, seek to
the end and write, but two shells appending to one log would then
write over each other's bytes: each sought to the end it saw. So
@racket[O_APPEND] is a flag of the open (@racket[K_OPEN_APPEND]) and
every @racket[write] through the description puts the position at the
end first, as the file system holds the end @emph{then}
(@racket[k_vfs_size_fn], a hook the disk and RAM file systems fill
from their inode or node: the vnode's own copy of the size is as of
the lookup). A @racket[lseek] on such a description moves the position
for a read, and the next write is at the end again.

@bold{Names that fit.} A word with @tt{*} or @tt{?} in it, after the
program's name, is cut into its directory part (the working directory
when it has no slash) and its pattern; every name the directory lists
that fits the pattern (@racket[fits]: @tt{*} any run of characters,
@tt{?} one, anything else itself, with no name between the letters
of the pattern unless a @tt{*} is there) takes the word's place in the
argument vector, in the directory's order, each with the directory
part in front. A name starting with @tt{.} fits only a pattern
starting with @tt{.}. A word nothing fits stays as it is, so a program
can still be told a name with a star in it. The names are copies in a
pool the parser fills once per line, so the children see them when
they are started. There is no @tt{[} for a set of characters, no
@tt{**}, and a quoted star fits too (the quotes are gone by then).

@bold{cat with names.} @filepath{unix/examples/cat.c} copied
descriptor 0 only, which is what the pipeline lesson needed; now each
name on its command line is opened and copied in turn, descriptor 0
when there is none, and a name that cannot be read is said on
descriptor 2.

The twenty-seventh program (@filepath{unix/examples/user_hello.c})
runs a script in the shell: writes one line to a file, appends a
second, writes a third to another file, and has @tt{cat} copy both by
a pattern (the three lines in order); echoes a word nothing fits (it
comes back as it is); sets a name and echoes it. Then the kernel's
side is checked without the shell: a description opened with
@racket[O_APPEND] writes after the bytes a second description wrote
since, and still does after a @racket[lseek] on it. One bit per
check:

@verbatim{
[unix  ] user reports 30
}

@itemize[
 @item{@bold{What a reader should take away.} Appending is a property
  of the description, not something the program does before writing;
  a pattern is matched in the shell, which hands the program plain
  names.}
 @item{@bold{What is not here yet.} No @tt{[...]}, no @tt{**}, no
  tilde, no brace expansion, no @tt{$?} or positional parameters, and
  no sorting of the names (the directory's order is what the program
  gets).}
]

@section[#:tag "guide-unix-symlink"]{Bellows: symbolic links}

A hard link is a second name of an inode, in the same file system. A
@emph{symbolic} link is a file of its own whose bytes are a path: the
name is resolved again, when something opens it, and the path may lead
to another file system, or nowhere. Milestone 28 adds them to the disk
file system and the VFS.

@bold{The file system's part.} An inode of type 3 is a symbolic link:
its target is text in its first block, and @racket[size] is the
text's length. The vnode of such an inode has kind
@racket[K_VNODE_LINK], a read hook (the target is read like a file's
bytes) and no write hook. @racket[diskfs_symlink] makes the inode and
the block, writes the target, and adds the entry; removing the link
is @racket[unlink] of a file (the inode and its block go). Only the
disk file system has symbolic links: the RAM file system and the
image have no hook for them (@racket[k_vfs_symlink_fn] is
@racket[NULL] there), and @racket[symlink] there fails with
@racket[ENOENT].

@bold{The VFS's part.} @racket[k_vfs_lookup] now follows a symbolic
link that is the last component of a path: the target is read, and
if it starts with @tt{/} it replaces the path; if not, it is
appended to the absolute path of the link's directory. Then the path
is looked up again, at most @racket[K_VFS_LINK_DEPTH] times, and
@racket[ELOOP] says it gave up. @racket[k_vfs_lookup_link] is the
lookup that answers the link itself: @racket[unlink] uses it, so
removing a link removes the link and not what it names, and so do
@racket[lstat] and @racket[readlink]. A link in the middle of a path
is not followed: the file system's walk needs a directory there and
finds a link. That is the simplification to remember.

@bold{The calls.} @racket[symlink(target, path)] makes a link;
@racket[readlink(path, buf, n)] copies the target into the buffer (at
most @racket[n] bytes, not terminated) and returns how many;
@racket[lstat] is @racket[stat] without following the last component
(@racket[S_IFLNK] and size 0). @racket[stat] follows the link, and
@racket[open] with @racket[O_CREAT] through a loop reports
@racket[ELOOP] rather than making a file.

The twenty-eighth program (@filepath{unix/examples/user_hello.c})
writes a file on the disk, makes a link to it by a relative name and
reads the file through the link; checks that @racket[stat] sees a
file and @racket[lstat] a link; reads the target back and is refused
on a plain file; makes a link in a subdirectory with @tt{..} in its
target and reads through it; makes a link that names itself and is
refused with @racket[ELOOP]; makes the first link again
(@racket[EEXIST]), removes it, and finds the file still there. One
bit per check:

@verbatim{
[unix  ] user reports 126
}

@itemize[
 @item{@bold{What a reader should take away.} A symbolic link is a
  file whose content is a path, resolved at lookup time relative to
  the link's directory; the kernel, not the file system, follows it;
  the calls that see the link itself are the ones with an @tt{l} or
  a @tt{read} in their name.}
 @item{@bold{What is not here yet.} A link in the middle of a path
  is not followed; the RAM file system has no symbolic links; there
  is no @tt{ln -s} in the shell and no @tt{ls -l}; the target is not
  checked when the link is made (a dangling link is allowed).}
]

@section[#:tag "guide-unix-time"]{Bellows: the clock and sleeping}

The kernel has counted ticks since it started (@racket[k_proc_ticks],
and the time limit of milestone 25 is in ticks), and the HAL has
counted milliseconds (@racket[hal_millis]: the tick interrupt adds to
it, and so does @racket[hal_tick_wake] when the tickless idle starts
the tick again, so a sleep with the tick stopped loses nothing).
Milestone 29 gives programs the clock, and a sleep that asks the
clock.

@bold{One clock.} The board has no time of day: nothing in it knows
the date, and nothing sets one. So @racket[gettimeofday]
(@racket[K_SYS_GETTIMEOFDAY], seconds and microseconds in a
@racket[struct timeval]) and @racket[clock_gettime]
(@racket[K_SYS_CLOCK_GETTIME], seconds and nanoseconds in a
@racket[struct timespec], for @racket[CLOCK_REALTIME] or
@racket[CLOCK_MONOTONIC]) answer the same reading: milliseconds since
the board started, times a thousand. Any other clock is
@racket[EINVAL]. A program that needs the date reads it from outside
(a server, a battery-backed chip), and the call to set it is not here
yet.

@bold{A sleep that asks the clock.} @racket[sleep] of the first
milestones blocks for a number of ticks: the tick it is woken at is
the @racket[n]-th from now, so a one-second sleep is somewhere
between 900 and 1000 ms. @racket[nanosleep] (@racket[K_SYS_NANOSLEEP])
takes a time instead, and keeps the request: the kernel notes the
reading the call may end at (@racket[sleep_until_ms] in the process),
blocks the process to the next tick (@racket[k_proc_block_until],
which starts the tick when it was stopped), and when the tick makes
the process run the call again, the call reads the clock once more:
past the reading, it answers 0; before it, it sleeps to the next tick
again. A sleep is at least the request, at most a tick more: a
request shorter than a tick ends at the next tick boundary. The time
left is zero when the call ends (nothing interrupts a sleep here).
@racket[sleep] is @racket[nanosleep] now, so it is a second at least.

The twenty-ninth program (@filepath{unix/examples/user_hello.c}) asks
the time, sleeps a millisecond and a quarter second and checks that
the clock moved by at least that and under half a second, that the
two clocks agree within 5 ms, that an unknown clock is refused, that
a request of nothing returns at once and a null request is
@racket[EFAULT], and that @racket[sleep(1)] is a second at least. One
bit per check:

@verbatim{
[unix  ] user reports 254
}

@itemize[
 @item{@bold{What a reader should take away.} A tick is the kernel's
  unit and the clock is the program's; a sleep is a deadline, and a
  deadline is kept across the ticks it takes.}
 @item{@bold{What is not here yet.} No time of day and no call to set
  it; no clock with a finer reading than a millisecond; nothing
  interrupts a sleep, so the time left is never anything but zero.}
]

@section[#:tag "guide-unix-mount"]{Bellows: mounting at run time}

Every file system so far was mounted by the kernel as it started: the
image at @tt{/bin}, the RAM file system at @tt{/tmp}, the devices at
@tt{/dev}, the disk at @tt{/disk}. Milestone 30 lets a program give a
file system a second mount point, and take one away.

@bold{What mounting is here.} A mount point is @tt{/} and one name:
the table is keyed on the first component of a path
(@racket[mount_for]), so @tt{/mnt} can be a mount point and
@tt{/a/b} cannot. @racket[mount(source, target)] copies the table
entry of @racket[source] to a free slot under @racket[target]
(@racket[k_vfs_bind]): the two names answer the same files, and what
one writes the other reads. That is a bind mount, and it is the only
mount there is: a file system is made once, at boot, and no call makes
one on a device. The table has two free slots (@racket[K_MAX_MOUNTS]
6), and the name of a mount made this way is a copy the kernel keeps
(@racket[s_prefixes]), not the program's buffer.

@bold{Taking a name away.} @racket[umount(target)] clears the table
entry (@racket[k_vfs_umount]): paths under the name resolve to nothing
from then on, and the root's listing no longer shows it. The file
layer refuses (@racket[k_file_umount], EBUSY) while a descriptor is
open on a file the mount answered: that file would go on working
under a name that no longer resolves. To know which mount answered a
file, the vnode now carries the mount's prefix (@racket[mount] in
@racket[k_vnode], which @racket[lookup_mount] sets after the file
system made the vnode: the file system starts from
@racket[k_vnode_init], which clears everything). A page mapped from a
file of the file system stays mapped, and a process whose working
directory is under the name keeps it: both are not checked.

The thirtieth program (@filepath{unix/examples/user_hello.c}) mounts
@tt{/tmp} at @tt{/mnt} and finds @tt{mnt} in the root's listing,
writes a file through one name and reads it through the other, is
refused a second mount at the same name (EBUSY), a source that is not
mounted (ENOENT) and a target of two names (EINVAL), is refused
@racket[umount] while a file is open (EBUSY), then takes the name
away and finds the path under it gone, and is told nothing is
mounted there any more (ENOENT). One bit per check:

@verbatim{
[unix  ] user reports 383
}

@itemize[
 @item{@bold{What a reader should take away.} A mount is a name for a
  file system in a table the kernel walks for the first component of
  every path; a second name is the same files.}
 @item{@bold{What is not here yet.} No file system made on a device
  at run time (a second disk, a partition), no mount options, no
  mount below the first component, and a working directory or a
  mapped page under a name that is taken away is not refused.}
]

@section[#:tag "guide-unix-tools"]{Bellows: the tools over the calls}

Milestones 28 to 30 gave the kernel symbolic links, the clock and
mounting at run time, and each had a lesson that made the calls
itself. Milestone 31 gives them to the shell and the programs, which
is what a user of the system sees.

@bold{In the shell.} @tt{ln -s target name} makes a symbolic link
(@racket[symlink]; @tt{ln a b} stays the hard link); @tt{mount src
dst} and @tt{umount name} are the mount calls; @tt{sleep n} sleeps
@racket[n] seconds (@racket[nanosleep], so a second at least). All
are commands of the shell itself, like @tt{mkdir}, and the shell
reports a failure in its own words (@tt{sh: not linked}).

@bold{ls.} An argument that is not a directory is listed as itself:
the name after the last slash, the size after a file, and after a
link an arrow and its target (@racket[lstat] then @racket[readlink];
@racket[stat] would follow the link and show the file it names).
There is still no long form.

@bold{uptime.} @filepath{unix/examples/uptime.c} writes the one
clock there is, the time since the board started, to a millisecond:
@tt{up 13.757 s}. A @tt{date} would need a time of day, which the
board does not have.

The thirty-first program (@filepath{unix/examples/user_hello.c})
runs a script in the shell that makes a link and tries the same name
again, lists the link, mounts @tt{/tmp} at @tt{/mnt}, lists the root,
takes the name away, sleeps a second and runs @tt{uptime}; then it
checks that the shell's output has the arrow and the target, the
refusal, the mount point in the root's listing and the uptime line,
that the link is on the disk, that the second was a second, and that
the name is free after the shell's @tt{umount}. The output is read
as the shell writes it: the pipe holds 64 bytes, and a shell nobody
reads would wait on it. One bit per check:

@verbatim{
[unix  ] user reports 766
}

@itemize[
 @item{@bold{What a reader should take away.} The tools are thin: each
  is one call and a line of text, and the shell's built-ins are the
  calls that change the shell itself or wait.}
 @item{@bold{What is not here yet.} No long @racket[ls] (the kind,
  the size and the name in columns), no @tt{ln} without @tt{-s}
  refusing a directory, no @tt{sleep} shorter than a second, no
  @tt{kill}, @tt{ps} or @tt{pwd}.}
]

@section[#:tag "guide-unix-dir"]{Bellows: directories}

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

@section[#:tag "guide-unix-ramfs"]{Bellows: a writable file system}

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
 @racket[data] for them and the loader copies from it; one that keeps
 them elsewhere sets @racket[data] to NULL and the loader reads the
 program through the vnode instead (@secref["guide-unix-disk-exec"]).}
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

@section[#:tag "guide-unix-posix"]{Bellows: the POSIX layer}

A Unix program does not call @racket[hal_user_syscall]; it calls
@tt{open}, @tt{read}, @tt{fork}. Milestone 8 (5) gives it those names:
@filepath{unix/compat/posix} is a set of headers (@tt{unistd.h},
@tt{fcntl.h}, @tt{pthread.h}, @tt{sys/mman.h}) in which every function
is a @tt{static inline} wrapper on one system call, with C types around
it. Nothing in the kernel knows the layer exists: the kernel's ABI stays
@racket[hal_user_syscall] and the @racket[K_SYS_*] numbers, the flags
are the kernel's own values (@racket[O_WRONLY] is
@racket[K_OPEN_WRONLY]), and a program that wants the raw calls keeps
them. errno is the one name that is not a call (@secref["guide-unix-errno"]).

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
 (@racket[K_PROC_MMAP_VA]); a program's heap, with no file behind it.
 A file behind it is milestone 20 (@secref["guide-unix-mmap-file"]).}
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

@margin-note{Not here: @tt{exec}
from a thread (refused: its image is not its own to replace). It
needs something the kernel does not have yet; see docs/HISTORY.md.
Detached threads came with milestone 26
(@secref["guide-unix-detach"]). @tt{munmap} and @tt{mmap} of a file came with milestone 20
(@secref["guide-unix-mmap-file"]), mutexes and condition variables
with milestone 21 (@secref["guide-unix-futex"]), errno and the thread's
own block with milestone 23 (@secref["guide-unix-errno"]).}

@section[#:tag "guide-unix-wait"]{Bellows: waiting for the other side}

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

@section[#:tag "guide-unix-shell"]{Bellows: a shell, a heap, and @tt{select}}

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

@margin-note{Not here: @tt{sbrk} only grows and shrinks the end (the
heap over it is the program's own, milestone 14); @tt{select} here has
no timeout and no write sets (the hooks are there for both; a time
limit is milestone 25, @secref["guide-unix-timeout"]); @tt{execve}
has no environment, and a fault on a bad @racket{argv} is the
program's. The shell of this section is
the one of milestone 9; quotes, redirection, pipes between programs
and background jobs are milestone 13 (@secref["guide-unix-shell2"]);
@tt{>>}, names fitted with @tt{*} and @tt{?} and @tt{cat} with file
names are milestone 27 (@secref["guide-unix-append"]); @tt{ln -s},
@tt{mount}, @tt{umount}, @tt{sleep} in seconds and @racket[ls] with
the target of a link are milestone 31 (@secref["guide-unix-tools"]).}


@include-section["../../docs/hal.scrbl"]

@section[#:tag "ref-hal-user"]{User tables: @filepath{hal/mmu.h}, @filepath{unix/kernel/k_page.h}}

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

@section[#:tag "ref-hal-pages"]{Pages: @filepath{unix/kernel/k_page.h}}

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

@section[#:tag "ref-threads"]{Kernel threads (Bellows)}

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

@section[#:tag "ref-elf"]{ELF loader (Bellows)}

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
@defproc[(k_elf_check_file [read procedure?] [rctx any/c] [size exact-nonnegative-integer?] [info (or/c false/c (box/c k_elf-info?))]) boolean?]{The
check of @racket[k_elf_check] for a program that is not in memory:
@racket[(read rctx off buf n)] reads up to @racket[n] bytes of the file
at @racket[off] into a kernel buffer (a vnode's read function, called
with the vnode as @racket[rctx]); the ELF header and the program
headers, which must fit in the first page, are read that way and the
segments are checked against @racket[size].}
@defproc[(k_elf_load_file [read procedure?] [rctx any/c] [size exact-nonnegative-integer?] [segment procedure?] [ctx any/c] [info (or/c false/c (box/c k_elf-info?))]) boolean?]{Checks
the program as @racket[k_elf_check_file] does, then loads it through
@racket[segment], called as @racket[(segment ctx vaddr file_off #f filesz
memsz)] once per loadable segment: the bytes are not in memory, and the
caller takes them from @racket[file_off] through @racket[read]
(@secref["guide-unix-disk-exec"]).}

@section[#:tag "ref-proc"]{Processes (Bellows)}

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
program: 8 arguments and @racket[K_PROC_ENV_MAX] (8) environment strings,
each up to @racket[K_PROC_ARG_BYTES] (64) bytes.}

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

@defproc[(k_proc_execve [path string?] [argv exact-nonnegative-integer?] [envp exact-nonnegative-integer?]) exact-integer?]{The
same with an argument vector and an environment: @racket[argv] and
@racket[envp] are user addresses of arrays of user addresses of
NUL-terminated strings ending in a NULL pointer (up to
@racket[K_PROC_ARG_MAX] and @racket[K_PROC_ENV_MAX] strings of
@racket[K_PROC_ARG_BYTES] bytes, the rest dropped; @racket[envp] may be
0 for none). The strings are copied into kernel memory before the old
table is released and written onto the new program's stack, each array
under its strings, the environment's above the arguments'; the program
starts with the count in r0, the arguments' array in r1 and the
environment's in r2. -1 as for @racket[k_proc_exec].
(@secref["guide-unix-env"])}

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
@defproc[(k_proc_idle_stats [stops (and/c box? (box/c exact-nonnegative-integer?))]
[ticks (and/c box? (box/c exact-nonnegative-integer?))]) void?]{Tickless
idle: stores into @racket[stops] how many times the idle loop stopped the
tick because nothing ran, and into @racket[ticks] how many ticks passed
that way (@secref["guide-unix-tickless"]).}
@defproc[(k_proc_signal [pid pid?] [sig exact-nonnegative-integer?]) void?]{Sets
the pending bit @racket[sig] of process @racket[pid] (@racket[K_SIG_*];
the bit number is the POSIX number). A @racket[K_SIG_KILL] to a process
blocked in a call makes it RUNNING at once so that the loop ends it;
nothing for an invalid pid or number
(@secref["guide-unix-signals"]).}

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
@defproc[(k_proc_block_until [tick exact-nonnegative-integer?]) void?]{As
@racket[k_proc_block], and the process is also made RUNNING when the
tick count reaches @racket[tick] (0: no limit), the call made again
with @racket[k_proc_timed_out] true. Never returns.}
@defproc[(k_proc_timed_out) boolean?]{Whether the running process came
out of a call blocked by @racket[k_proc_block_until] by the tick and
not by what it waited for; true once per call that ran out of time.}
@defproc[(k_proc_user_writable [va exact-nonnegative-integer?] [n exact-nonnegative-integer?]) void?]{Before
the kernel writes @racket[n] bytes at the user address @racket[va] for
the program, copies every page of the range the program shares since a
fork (copy on write), as the program's own write would have been.}

@section[#:tag "ref-files"]{Files (Bellows)}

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

@subsection{Block devices: @filepath{unix/kernel/k_blk.h}}

@defproc[(k_blk_register [blk k_blk?]) boolean?]{Puts the block device in
the table under its name; false when the table (@racket[K_MAX_BLKS] 2)
is full or the name is taken. A @deftech{k_blk} holds a name, a count of
@racket[K_BLK_SECTOR] 512-byte sectors, a @racket[read] that fills a
buffer with one sector and a @racket[write] that takes one (NULL for a
medium that cannot be written).}
@defproc[(k_blk_find [name string?]) (or/c false? k_blk?)]{The block
device with that name.}
@defproc[(k_blk_vnode_read [file k_vnode?] [pos exact-nonnegative-integer?] [buf bytes?] [n exact-nonnegative-integer?]) exact-integer?]{The
read function of a block device's vnode under @tt{/dev} (a
@racket[K_VNODE_BLK]): the bytes at @racket[pos], whole sectors under
it; the end of the medium ends the read. @racket[k_blk_vnode_write]
is the write: bytes in the middle of a sector change those alone.
@racket[k_file_lseek] moves the position (@secref["guide-unix-blk"]).}
@defproc[(k_virtio_blk_init) exact-nonnegative-integer?]{@filepath{unix/kernel/k_virtio_blk.c};
brings up the first virtio-blk device the board has
(@racket[hal_board_virtio_mmio]) over the modern virtio-mmio transport
and registers it as the block device @tt{vblk}; how many sectors the
disk has, or 0 when there is no such device.}

@subsection{Paths: @filepath{unix/kernel/k_vfs.h}}

@defproc[(k_vfs_mount [prefix string?] [lookup procedure?] [create (or/c procedure? #f)]
[mkdir (or/c procedure? #f)] [remove (or/c procedure? #f)]) boolean?]{Mounts
a file system at @tt{/<prefix>}: @racket[(lookup path out)] answers for
the rest of the path below the mount point, clean and absolute,
components separated by slashes, @racket[""] for the mount point
itself; @racket[(create path out)] makes a file there,
@racket[(mkdir path)] a directory, @racket[(remove path directory)] an
entry (a file, or a directory that is empty); @racket[#f] for any of
the three means the file system cannot (read-only, no directories).}
@defproc[(k_vfs_normalize [path string?] [cwd (or/c string? #f)] [out string?]) boolean?]{Makes
@racket[path] absolute under @racket[cwd] (the working directory;
@tt{/} for @racket[#f]) and clean: @tt{"."} dropped, @tt{".."}
resolved against the component before it, repeated slashes collapsed,
no slash at the end; writes it to @racket[out] (@racket[K_VFS_PATH_MAX]
characters at most). False for a malformed path or a long one
(@secref["guide-unix-mkdir"]).}
@defproc[(k_vfs_lookup [path string?] [cwd (or/c string? #f)] [out (box/c k_vnode?)]) boolean?]{Resolves
a path, relative to @racket[cwd] (@tt{/bin/user_hello},
@tt{/bin/etc/motd}, @tt{/tmp/hello}, @tt{../bin}, @tt{/dev}, @tt{/} for
the directory of mount points) to a @deftech{k_vnode}: a device
(@racket[K_VNODE_DEV]), a file (@racket[K_VNODE_FILE], with its size
and its read and write functions) or a directory (@racket[K_VNODE_DIR],
with its listing function). False for a malformed path (a component
over @racket[K_VFS_NAME_MAX], too long) and for a file in the middle of
a path. A symbolic link that is the last component is followed
(@secref["guide-unix-symlink"]); @racket[ELOOP] when that goes on
past @racket[K_VFS_LINK_DEPTH] times.}
@defproc[(k_vfs_lookup_link [path string?] [cwd (or/c string? #f)] [out (box/c k_vnode?)]) boolean?]{As
@racket[k_vfs_lookup], and a symbolic link is answered as itself:
kind @racket[K_VNODE_LINK], its size the target's length and its read
function the way to read the target.}
@defproc[(k_vfs_symlink [target string?] [path string?] [cwd (or/c string? #f)]) boolean?]{Makes
a symbolic link at @racket[path] whose text is @racket[target], through
the mount's @racket[symlink] function; false when the file system has
no symbolic links, the directory is not there or the entry is.}
@defproc[(k_vfs_readlink [path string?] [cwd (or/c string? #f)] [buf bytes?] [n exact-nonnegative-integer?]) exact-integer?]{Copies
the target of the link at @racket[path] into @racket[buf] (at most
@racket[n] bytes, not terminated) and returns how many; -1 when the
path does not name a symbolic link.}
@defproc[(k_vfs_bind [source string?] [target string?]) exact-integer?]{Mounts
the file system mounted at @racket[/source] at @racket[/target] too
(the same table entry under a second name; a copy of the name is
kept); 0, or -EINVAL, -ENOENT, -EBUSY or -ENFILE
(@secref["guide-unix-mount"]).}
@defproc[(k_vfs_umount [target string?]) exact-integer?]{Clears the
table entry of @racket[/target]; 0, or -ENOENT.}
@defproc[(k_vfs_mount_point [path string?] [cwd (or/c string? #f)] [name bytes?]) boolean?]{Whether
@racket[path] is a mount point (@tt{/} and one name of at most
@racket[K_VFS_NAME_MAX] characters), and writes the name.}
@defproc[(k_vfs_create [path string?] [cwd (or/c string? #f)] [out (box/c k_vnode?)]) boolean?]{Makes
a file in the file system mounted there; false when the directory of
the last component is not there or the entry is.}
@defproc[(k_vfs_mkdir [path string?] [cwd (or/c string? #f)]) boolean?]{Makes
a directory there; false for the same reasons.}
@defproc[(k_vfs_remove [path string?] [cwd (or/c string? #f)] [directory boolean?]) boolean?]{Removes
the entry: a file, or a directory that is empty when @racket[directory]
is true; false when there is no entry of that kind there.}
@defproc[(k_vfs_link [existing string?] [path string?] [cwd (or/c string? #f)]) boolean?]{Makes
@racket[path] a second name for the file at @racket[existing], through
the mount's @racket[link] function; false when the two paths are not in
one mounted file system, it has no links (@secref["guide-unix-links"]).}
@defproc[(k_vfs_rename [from string?] [to string?] [cwd (or/c string? #f)]) boolean?]{Moves
the entry at @racket[from] to @racket[to] through the mount's
@racket[rename] function; false for the same reasons.}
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
@defproc[(k_vfs_truncate_fn [file k_vnode?]) exact-integer?]{The
type of the optional @racket[truncate] hook of a file's vnode: makes
the file empty (the RAM file system gives its pages back). NULL on a
file system that cannot; @racket[k_file_open] then ignores
@racket[K_OPEN_TRUNC].}

@subsection{Open files: @filepath{unix/kernel/k_file.h}}

@defproc[(k_file_open [pid pid?] [path string?] [flags exact-nonnegative-integer?]) exact-integer?]{Opens
the path for the process: a new open file description (the vnode and a
position) and the process's lowest free descriptor. -1 when the path
does not resolve or a table is full. @racket[K_OPEN_CREAT] makes the
file when it is not there and the file system can create it;
@racket[K_OPEN_TRUNC] asks the file system's @racket[truncate] hook to
make the file empty first and is cleared before the description is
made.}
@defproc[(k_file_read [pid pid?] [fd exact-integer?] [buf bytes?] [n exact-nonnegative-integer?]) exact-integer?]{Reads
up to @racket[n] bytes into the kernel buffer through the vnode's read
function; 0 at end of file, -1 on a bad descriptor. On a directory, one
name per call, NUL-terminated (when @racket[n] is at least the name's
length plus one), 0 at the end of the list.}
@defproc[(k_file_write [pid pid?] [fd exact-integer?] [buf bytes?] [n exact-nonnegative-integer?]) exact-integer?]{Writes
to a device or, through the vnode's write function, to a file or a block
device; -1 on a bad descriptor or a read-only file system. On a file the
description's position moves by what was written; a stream has no
position.}
@defproc[(k_file_lseek [pid pid?] [fd exact-integer?] [offset exact-integer?] [whence exact-nonnegative-integer?] [pos box?]) exact-integer?]{Sets
the description's position to @racket[offset] from @racket[K_SEEK_SET],
@racket[K_SEEK_CUR] or @racket[K_SEEK_END] and writes it to
@racket[pos]; 0, or -1 on a bad descriptor, a vnode with no position or
a position before the start.}
@defproc[(k_file_close [pid pid?] [fd exact-integer?]) exact-integer?]{Closes
the descriptor, the description when that was its last one.}
@defproc[(k_file_stat [path string?] [cwd (or/c string? #f)] [kind (box/c exact-nonnegative-integer?)] [size (box/c exact-nonnegative-integer?)]) exact-integer?]{Resolves
the path once and writes the vnode's kind (a device, a file, a directory,
a block device) and a file's or a block device's size (0 for
anything else) to @racket[kind] and @racket[size]; 0, or -1 when the
path does not resolve (@secref["guide-unix-stat"]).}
@defproc[(k_file_symlink [target string?] [path string?] [cwd (or/c string? #f)]) exact-integer?]{Makes
a symbolic link (@racket[k_vfs_symlink]); -1 (@racket[EEXIST]) when
the name is taken, -1 (@racket[ENOENT]) when the directory is not
there or the file system has none (@secref["guide-unix-symlink"]).}
@defproc[(k_file_readlink [path string?] [cwd (or/c string? #f)] [buf bytes?] [n exact-nonnegative-integer?]) exact-integer?]{The
target's length, copied into @racket[buf]; -1 (@racket[EINVAL] for
a thing that is not a link, @racket[ENOENT] for no such path).}
@defproc[(k_file_stat_link [path string?] [cwd (or/c string? #f)] [kind (box/c exact-nonnegative-integer?)] [size (box/c exact-nonnegative-integer?)]) exact-integer?]{As
@racket[k_file_stat], and a symbolic link is the thing described
(kind @racket[K_VNODE_LINK], size 0).}
@defproc[(k_file_mount [source string?] [target string?] [cwd (or/c string? #f)]) exact-integer?]{Mounts
the file system at @racket[source] at @racket[target] too
(@racket[k_vfs_bind]); -1 with EINVAL, ENOENT, EBUSY or ENFILE
(@secref["guide-unix-mount"]).}
@defproc[(k_file_umount [target string?] [cwd (or/c string? #f)]) exact-integer?]{Takes
the mount at @racket[target] away (@racket[k_vfs_umount]); -1 with
ENOENT, or EBUSY while a descriptor is open on a file it answered.}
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
@defproc[(k_file_select [pid pid?] [nfds exact-nonnegative-integer?] [readfds (or/c false/c box?)] [writefds (or/c false/c box?)] [timeout_ticks exact-nonnegative-integer?]) exact-integer?]{Asks
every descriptor below @racket[nfds] that is set in @racket[readfds]
and @racket[writefds] (each a word of bits, @racket[K_FD_SET_MAX]
descriptors) whether it can be read or written now (@racket[k_vfs_ready_fn]);
the sets are reduced to those that can, and the count is the answer.
Nothing ready and something that can become ready: the process waits on
each such vnode and is blocked until one wakes it or, when
@racket[timeout_ticks] is not 0, until that many ticks have passed
(@racket[k_proc_block_until]); the call is made again then and answers
0 with both sets empty if nothing became ready in time. -1 for a set
descriptor that is not open. Either set may be NULL.}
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
@tt{/tmp}: @racket[K_RAMFS_NODES] entries, the root, directories and
files together, each file up to @racket[K_RAMFS_MAX_PAGES] pages of
@racket[K_PAGE] (@filepath{unix/kernel/k_page.h}), made by
@racket[k_file_open] with @racket[K_OPEN_CREAT] and by @tt{mkdir},
removed by @tt{unlink} and @tt{rmdir}, gone at reset. A read or write
goes a page at a time; a page the file never reached reads as zero
(@secref["guide-unix-mkdir"]).}

@subsection{The disk file system: @filepath{unix/kernel/k_diskfs.h}}

@defproc[(k_diskfs_mount [blk_name string?] [blocks (or/c false/c box?)] [inodes (or/c false/c box?)]) boolean?]{Mounts
the Bellows disk file system found on the block device @racket[blk_name]
(@racket[k_blk_find]) at @tt{/disk}, read and write; @racket[blocks] and
@racket[inodes], when boxes, receive what the superblock says. False
when there is no such device, it cannot be written, or what is on it is
not a Bellows file system of this version (the magic @tt{BELLOWS-FS1},
version 1, a layout this code can mount). The format is in the header:
the superblock, the block bitmap and the inode table in the first four
blocks, 32 inodes of 32 bytes (type, links, size, five direct blocks, one
indirect block of 128 block numbers), data from block 4; a directory is
whole blocks of 20-byte entries (a name of 16 bytes and an inode number,
25 to a block) in its direct blocks. A file is at most
@racket[K_DISKFS_MAX_FILE] bytes; a write past it is refused. No cache,
no journal; every operation runs with interrupts masked
(@secref["guide-unix-diskfs"]).}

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

The layer is a set of headers of static inline functions, one system call
each; the manual gives them here as the program sees them.

@defproc[(open [path string?] [flags exact-integer?]) exact-integer?]{@tt{unistd.h};
@tt{O_RDONLY}, @tt{O_WRONLY}, @tt{O_RDWR}, @tt{O_CREAT} and
@tt{O_TRUNC} (an existing file is made empty first; a file system
without a @racket[truncate] hook ignores it) and @tt{O_APPEND} (every
write goes to the end of the file as the file system holds it then,
@secref["guide-unix-append"]) are in @tt{fcntl.h}. The
same file has @racket[read], @racket[write], @racket[close],
@racket[dup], @racket[dup2], @racket[pipe], @racket[fork],
@racket[waitpid] (a pid, or -1 for any child; the code goes to the
second argument; the third is @racket[WNOHANG]: return 0 when no child
has ended, -1 when there is none), @racket[getpid], @racket[_exit], @racket[execv] (a program and its
argument vector), @racket[execve] (the same and an environment),
@racket[environ] (the array the program started with, r2) and
@racket[getenv] (@secref["guide-unix-env"])} and @racket[sleep]
(seconds, rounded to whole ticks); @racket[sbrk] moves the end of the
data and returns the old end.}
@defproc[(select [nfds exact-nonnegative-integer?] [readfds (or/c false/c fd-set?)] [writefds (or/c false/c fd-set?)]) exact-integer?]{@tt{sys/select.h};
@racket[fd_set] is a word of bits (@racket[FD_ZERO], @racket[FD_SET],
@racket[FD_ISSET]); waits until a descriptor of the sets can be read
or written, leaves in the sets the ones that can and returns how
many, or -1. The sets may be NULL.}
@defproc[(select_timeout [nfds exact-nonnegative-integer?] [readfds (or/c false/c fd-set?)] [writefds (or/c false/c fd-set?)] [ticks exact-nonnegative-integer?]) exact-integer?]{@tt{sys/select.h};
as @racket[select], and gives up after @racket[ticks] of the kernel's
tick (100 ms each) with 0 and both sets empty when nothing became ready
in time; 0 is @racket[select]. The limit is the shortest at one tick:
there is no call that only looks (@secref["guide-unix-timeout"]).}
@defproc[(pthread_detach [thread pthread-t?]) exact-integer?]{@tt{pthread.h};
detaches the thread (@racket[K_SYS_DETACH]): it is reaped as it ends
and @racket[pthread_join] never finds it (-1, ECHILD). The thread may
be the caller (@racket[pthread_self]). 0, or -1 (ESRCH: no such thread
here; EINVAL: not a thread).}
@defproc[(pthread_self) pthread-t?]{@tt{pthread.h}; the calling
thread's id (@racket[getpid]: a thread is a process).}
@defproc[(gettimeofday [tv timeval?] [tz (or/c false/c bytes?)]) exact-integer?]{@tt{sys/time.h};
fills @racket[tv] with the clock's reading, seconds and microseconds
since the board started (the board has no time of day; @racket[tz] is
not read); 0 (@secref["guide-unix-time"]).}
@defproc[(clock_gettime [clock exact-nonnegative-integer?] [ts timespec?]) exact-integer?]{@tt{time.h};
fills @racket[ts] with the clock's reading, seconds and nanoseconds,
for @racket[CLOCK_REALTIME] and @racket[CLOCK_MONOTONIC] (one clock
here, the same as @racket[gettimeofday]); -1 (EINVAL) for another
clock.}
@defproc[(nanosleep [req timespec?] [rem (or/c false/c timespec?)]) exact-integer?]{@tt{time.h};
sleeps for the time in @racket[req], at least that long and at most a
tick (100 ms) more: the kernel sleeps to the next tick and asks the
clock again (@racket[K_SYS_NANOSLEEP]); 0, with the time left (zero)
written to @racket[rem]; -1 (EFAULT) when @racket[req] is NULL. A
request of zero returns at once.}
@defproc[(sleep [seconds exact-nonnegative-integer?]) exact-nonnegative-integer?]{@tt{unistd.h};
sleeps for @racket[seconds] through @racket[nanosleep] (at least that
long); 0.}
@defproc[(mount [source string?] [target string?]) exact-integer?]{@tt{sys/mount.h};
gives the file system at the mount point @racket[source] the mount
point @racket[target] too (both @tt{/} and one name); 0, or -1
(EINVAL, ENOENT, EBUSY, ENFILE) (@secref["guide-unix-mount"]).}
@defproc[(umount [target string?]) exact-integer?]{@tt{sys/mount.h};
takes the mount point @racket[target] away; 0, or -1 (ENOENT when
nothing is mounted there, EBUSY while a descriptor is open on a file
it answered).}
@defproc[(pthread_create [thread (box/c pthread-t?)] [fn procedure?] [arg any/c]) exact-integer?]{@tt{pthread.h};
starts a thread (@racket[K_SYS_THREAD]) running @racket[(fn arg)] in
the caller's address space; with @racket[pthread_join]
(@racket[waitpid] on the thread) and @racket[pthread_exit].}
@defproc[(futex_wait [addr any/c] [val exact-nonnegative-integer?]) exact-integer?]{@tt{pthread.h};
@racket[K_SYS_FUTEX_WAIT]: the caller sleeps until a @racket[futex_wake]
of @racket[addr] in the same address space, unless the word at
@racket[addr] is not @racket[val] (-1 at once). 0 when woken.}
@defproc[(futex_wake [addr any/c] [n exact-integer?]) exact-integer?]{@tt{pthread.h};
@racket[K_SYS_FUTEX_WAKE]: wakes up to @racket[n] waiters on @racket[addr]
in the caller's address space; how many were woken.}
@defproc[(pthread_mutex_lock [m any/c]) exact-integer?]{@tt{pthread.h};
takes the mutex: an atomic exchange of its word, and a
@racket[futex_wait] on it while another thread holds it; with
@racket[pthread_mutex_unlock] (the word to 0 and a @racket[futex_wake] of
one waiter), @racket[pthread_mutex_trylock],
@racket[pthread_mutex_init], @racket[pthread_mutex_destroy] and
@racket[PTHREAD_MUTEX_INITIALIZER].}
@defproc[(pthread_cond_wait [c any/c] [m any/c]) exact-integer?]{@tt{pthread.h};
frees @racket[m], waits for the condition's counter to move
(@racket[futex_wait] on it), takes @racket[m] again; with
@racket[pthread_cond_signal] (the counter one more, one waiter woken),
@racket[pthread_cond_broadcast] (every waiter), @racket[pthread_cond_init],
@racket[pthread_cond_destroy] and @racket[PTHREAD_COND_INITIALIZER].}
@defproc[(errno) exact-integer?]{@tt{errno.h}; the reason the last call
that failed, failed: a word of the thread's own block, read through r9
with no system call (@secref["guide-unix-errno"]); the program may set
it, and a call that succeeds leaves it alone. The numbers
(@racket[ENOENT], @racket[EBADF], @racket[EINVAL], ...) are in
@filepath{unix/kernel/k_errno.h}, shared with the kernel. With
@racket[__errno_location], @racket[strerror] (the text for a number)
and @racket[perror] (@tt{"s: reason"} on descriptor 2).}
@defproc[(mmap [addr any/c] [len exact-nonnegative-integer?] [prot exact-integer?]
 [flags exact-integer?] [fd exact-integer?] [offset exact-integer?]) bytes?]{@tt{sys/mman.h};
@racket[MAP_ANONYMOUS]: zeroed pages for @racket[len] bytes at the address
space's next free address (@racket[K_SYS_MMAP]). Otherwise the pages of
descriptor @racket[fd] from byte @racket[offset] (a multiple of the page
size), read in when first touched (@racket[K_SYS_MMAPFILE]): private
(@racket[MAP_PRIVATE], the default: writes stay in the process) or
shared (@racket[MAP_SHARED]: writes go back to the file at @racket[munmap]
and at exit). @racket[addr] and @racket[prot] are ignored;
@racket[MAP_FAILED] when it is refused.}
@defproc[(munmap [addr any/c] [len exact-nonnegative-integer?]) exact-integer?]{@tt{sys/mman.h};
unmaps the pages in @racket[addr] to @racket[addr] + @racket[len] and
gives them back; a shared file mapping that starts at @racket[addr] is
written to its file first. 0, or -1 when no page of the range was
mapped (@racket[K_SYS_MUNMAP]).}
@defproc[(signal [sig exact-integer?] [fn (or/c false/c procedure?)]) (or/c false/c procedure?)]{@tt{signal.h};
asks for @racket[fn] to run on @racket[sig] (@racket[SIG_DFL] resets the
default, @racket[SIG_IGN] ignores; the handler is called with the signal
number), returns the disposition before (@racket[K_SYS_SIGACTION] with
@tt{__bellows_sigreturn} as the trampoline). The same file has
@racket[raise] (a signal to the caller), @racket[kill] (a signal to a
process, or to every other one for 0), @racket[alarm] (seconds, then
@racket[SIGALRM]; returns the seconds left before) and
@racket[sigprocmask] (@racket[SIG_BLOCK], @racket[SIG_UNBLOCK],
@racket[SIG_SETMASK] over a @racket[sigset_t] word of bits). A handler
runs with every other signal blocked and returns through the
trampoline (@secref["guide-unix-signals"]).}
@defproc[(mkdir [path string?]) exact-integer?]{@tt{sys/stat.h}; makes a
directory at @racket[path], relative to the working directory; 0, or -1
when a component before it is not a directory or the entry is there
(@secref["guide-unix-mkdir"]). @tt{unistd.h} has the other three:
@racket[chdir] (the working directory; -1 for a path that is not a
directory), @racket[unlink] (a file; -1 while a process has it open),
@racket[rmdir] (a directory that is empty) and @racket[link] (a second
name for a file, in the same file system; -1 for a directory or a
taken name).}
@defproc[(rename [from string?] [to string?]) exact-integer?]{@tt{stdio.h};
moves the entry at @racket[from] to @racket[to]: what @racket[to] named
is removed first (a file, or an empty directory when @racket[from] is a
directory too); -1 when the two are not in one file system, a
directory would go into itself, or the new name is a file a descriptor
still holds (as @racket[unlink] refuses). A descriptor on the old name
holds the file, not the name (@secref["guide-unix-links"]).}
@defproc[(stat [path string?] [st stat?]) exact-integer?]{@tt{sys/stat.h};
fills @racket[st.st_mode] (@racket[S_IFCHR] 1, @racket[S_IFREG] 2,
@racket[S_IFDIR] 3, @racket[S_IFBLK] 4, @racket[S_IFLNK] 5 for
@racket[lstat] only: the kernel's kinds) and @racket[st.st_size] (a
file's bytes, a block device's bytes, 0 otherwise); 0, or -1 when the
path does not resolve, and @racket[st] is then not written
(@secref["guide-unix-stat"]). A symbolic link is followed.}
@defproc[(lstat [path string?] [st stat?]) exact-integer?]{@tt{sys/stat.h};
as @racket[stat], and a symbolic link is the thing described
(@racket[S_IFLNK], size 0: the target is read with @racket[readlink]).}
@defproc[(symlink [target string?] [path string?]) exact-integer?]{@tt{unistd.h};
makes a symbolic link at @racket[path] whose text is @racket[target]
(read relative to the link's directory unless it starts with
@tt{/}); 0, or -1 (@racket[EEXIST] when the name is taken,
@racket[ENOENT] when the directory is not there or the file system
has no symbolic links: the RAM file system has none)
(@secref["guide-unix-symlink"]).}
@defproc[(readlink [path string?] [buf bytes?] [n exact-nonnegative-integer?]) exact-integer?]{@tt{unistd.h};
copies the target of the symbolic link at @racket[path] into
@racket[buf] (at most @racket[n] bytes, not terminated) and returns
how many; -1 (@racket[EINVAL]) when @racket[path] is not a symbolic
link, -1 (@racket[ENOENT]) when it is not there.}
@defproc[(lseek [fd exact-integer?] [offset exact-integer?] [whence exact-integer?]) exact-integer?]{@tt{unistd.h};
sets the position of the open file description of @racket[fd] to
@racket[offset] from @racket[SEEK_SET], @racket[SEEK_CUR] or
@racket[SEEK_END] (a file's or a block device's size) and returns the
position; -1 on a bad descriptor, a thing with no position (a pipe, a
character device, a directory) or a position before the start. A
position past the end is kept (@secref["guide-unix-blk"]).}
@defproc[(ftruncate [fd exact-integer?] [size exact-nonnegative-integer?]) exact-integer?]{@tt{unistd.h};
makes the open file @racket[size] bytes long: the bytes past it are
gone and their blocks are free again; 0, or -1 (@racket[EBADF] when the
descriptor is not open, @racket[EINVAL] when it is open for reading
only, @racket[EROFS] when the file system cannot). With
@racket[truncate] (the same by path) and @racket[fsync] (0: every
write reached the disk as it was made; @secref["guide-unix-size"]).}
@defproc[(opendir [path string?]) (or/c false/c dir?)]{@tt{dirent.h};
opens the directory at @racket[path] (relative to the working
directory) and keeps its descriptor in one of @racket[DIRS_MAX] 2 static
@racket[DIR] records; NULL when the path is not a directory, cannot be
opened, or both records are in use.}
@defproc[(readdir [dir dir?]) (or/c false/c dirent?)]{The next entry,
its name in @racket[d_name] (at most @racket[NAME_MAX] 15 characters);
NULL at the end of the directory.}
@defproc[(closedir [dir dir?]) exact-integer?]{Closes the descriptor
and frees the record; -1 for a record already closed.}
@defproc[(malloc [n exact-nonnegative-integer?]) (or/c false/c bytes?)]{@tt{stdlib.h};
a block of @racket[n] bytes on the heap the program keeps over
@racket[sbrk] (every block has an 8-byte header; a freed block is used
before the heap grows); NULL when no page is left. The same file has
@racket[free] (nothing for NULL), @racket[calloc] (zeroed) and
@racket[realloc] (copies what fits, frees the old block).}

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

