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
- The kernel's table is an identity map. The kernel is linked at its
  physical address, so the map is written before the MMU is on, and
  nothing in the kernel changes address when translation starts.
- Two attribute sets only: RAM (write-back, executable) and device
  (uncached, execute-never, in order). The board says which physical
  ranges are which; anything not listed is a fault.
- Translation is enabled with caches in the board's bring-up, before
  any peripheral register is written, so the kernel never runs a
  single instruction with the MMU off after boot.
- User address spaces are per process and live in TTBR0. The kernel
  moves to TTBR1 (a high virtual address, TTBCR.N = 1) in the same
  milestone that introduces user mode (M4), because that is the moment
  the low half has to become per process; until then the identity map
  is also the kernel's permanent map. The kernel image is relinked at a
  high virtual address at that point, not before.
- Second-level pages are introduced with user address spaces (M5), for
  user mappings only. Kernel mappings stay sections.

## Consequences

- One table, one walk, two attributes: a reader can hold the whole
  model in mind and compare it with the Linux kernel's own early page
  tables, which start from the same identity map.
- The kernel does not need a second table until M4, and M4's change is
  visible in one linker script and one HAL call, not spread over the
  kernel.
- Faults are precise and carry an address from milestone 3 on, which
  is what makes every later out-of-bounds bug a one-line report.
