# ADR 0004: Address spaces

Status: accepted

## Context

The unix profile targets a CPU with an MMU and a kernel that must one day
run processes that cannot see each other. The first table is written once
and every later decision about address spaces builds on it, so the shape
of that table is worth deciding before the first line of it.

ARMv7-A offers two descriptor formats (short and long, the long one
being the 40-bit LPAE format) and, in the short format, sections of
1 MB with optional second-level pages of 64 KB, 4 KB or 1 KB. It also
offers two table base registers: TTBR0 for the low part of the address
space and TTBR1 for the high part, split at a power of two chosen in
TTBCR.

## Decision

- Short-descriptor format, level 1 only: 1 MB sections. The kernel fits
  in a handful of sections and the walk is a single read. The long
  format buys address bits this board does not have.
- The kernel lives in the high half of the address space: its address
  of anything in RAM is the physical address with bit 31 set
  (`KVA_OFFSET`), and the image is linked there and loaded 0x80000000
  lower. The bootstrap (`hal/arm-a/startup.S`, in `.text.boot`, linked
  at its load address) is the only code that runs on physical
  addresses: it maps its own section under both addresses, turns the
  MMU on and jumps. (Milestones 1 to 3 ran on an identity map; M4
  replaced it, and this is the recorded outcome, not a second design.)
- Two attribute sets only: RAM (write-back, executable) and device
  (uncached, execute-never, in order). The board says which physical
  ranges are which; anything not listed is a fault. Kernel sections are
  privileged only; user sections are fully accessible.
- Translation is enabled before any C runs, so the kernel never
  executes a C instruction with the MMU off.
- User address spaces are per process and live in TTBR0; the kernel
  lives in TTBR1 (`TTBCR.N = 1`, split at 0x80000000). One physical
  table serves both: TTBR1 indexes it with address bits [31:20] (entry
  0xc00 for 0xc0000000) and TTBR0 with bits [30:20] (entry 0x400 for
  0x40000000, which is also the bootstrap's own section). Switching
  programs is one register write plus a TLB flush, and the kernel never
  has to be copied into a user table.
- Second-level pages (4 KB small pages) are for user mappings only
  (introduced in M8, for copy on write). Kernel mappings stay sections.

## Consequences

- One table, one walk, two attributes: a reader can hold the whole
  model in mind and compare it with the Linux kernel's own early page
  tables, which start from the same identity map.
- The kernel's half and a program's half are separated by the
  architecture, not by discipline: a program's wild pointer is a fault
  with the address in it, and the kernel's table is never reachable
  from user mode.
- Faults are precise and carry an address from milestone 3 on, which
  is what makes every later out-of-bounds bug a one-line report.
