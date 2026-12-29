# ADR 0001: Two kernel profiles sharing one HAL

Status: accepted

## Context

The project must teach both an RTOS and a Unix-style kernel well enough that a
reader can move on to FreeRTOS or Linux development. These two systems differ
in their core model, not just in features:

- an RTOS has one address space, fixed priorities, static linking and
  interrupt-context constraints;
- a Unix kernel has per-process page tables, user mode, ELF loading and a
  system call ABI.

## Decision

The repository holds two kernels, `rtos/kernel` and `unix/kernel`, built as
two profiles from the same tree. Both use one hardware abstraction layer
(`hal/`) and one build tool. They share no scheduler, no synchronisation code
and no memory model.

Each kernel has a compatibility layer under `compat/` (`rtos/compat/freertos`,
`unix/compat/posix`). The native kernel API stays clean; the compat layer is where
historical API shape lives, with a comment on every wart.

## Consequences

- A concept can be taught once in the guide and mapped to both worlds at the
  end of the chapter.
- Shared bugs (console, time base, interrupt masking) are fixed once.
- Boards need to provide only the HAL for a profile to boot.
- More code than a single kernel with a "real-time mode" switch, but each
  kernel stays simple enough to read in an afternoon.
