# Changelog

All notable changes to Anvil are recorded here. The format is based on
[Keep a Changelog](https://keepachangelog.com/).

## [Unreleased]

### Added

- RTOS: counting semaphores, non-recursive mutexes with priority inheritance,
  fixed-capacity queues, event groups (all/any waits, clear-on-exit) and
  fixed-size memory pools, every blocking call with a tick timeout.
  Blocking from interrupt context panics; gives, sends, sets and frees are
  safe from ISRs. A double free panics at the call that made it.
- HAL: `hal_in_isr`, `hal_irq_init`, `hal_irq_attach` and `hal_irq_pend`.
  On Cortex-M every external vector entry dispatches through one C handler;
  PendSV and SysTick run at the lowest exception priorities.
- RTOS demo and smoke test cover a semaphore given from a software-pended
  interrupt, priority inheritance observed as the owner's effective
  priority at release, a producer/consumer queue, a timed-out receive, an
  event wait satisfied by two separate sets, and a pool allocation that
  blocks until another task frees a block.
- Manual: guide chapter for milestone 2 and reference entries for the
  synchronisation API.

### Changed

- One idea per file: the synchronisation primitives are `k_sem`, `k_mutex`,
  `k_queue`, `k_event` and `k_pool`, each built on the kernel-private wait
  list in `k_wait.c`. The demos moved to `examples/rtos/`, one lesson per
  file, and both profile entry points (`examples/rtos/main.c`,
  `examples/unix/main.c`) live next to them, so `kernel/` knows nothing
  about a board.
- `racket tools/build.rkt check` enforces the layering: a directory may
  include only what the layers beneath it provide, and no inline assembly
  outside `hal/`. `test` runs it before compiling.
- Console output is atomic per line: `k_printf` runs with interrupts masked
  so pre-empted tasks cannot interleave characters.
- `cpsie i` is followed by `isb` so a pending exception is taken before the
  next instruction instead of at a later block boundary.
