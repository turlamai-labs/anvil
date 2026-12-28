# Changelog

All notable changes to Anvil are recorded here. The format is based on
[Keep a Changelog](https://keepachangelog.com/).

## [Unreleased]

### Added

- RTOS: counting semaphores, non-recursive mutexes with priority inheritance
  and fixed-capacity queues, every blocking call with a tick timeout.
  Blocking from interrupt context panics; gives and sends are safe from ISRs.
- HAL: `hal_in_isr`, `hal_irq_init`, `hal_irq_attach` and `hal_irq_pend`.
  On Cortex-M every external vector entry dispatches through one C handler;
  PendSV and SysTick run at the lowest exception priorities.
- RTOS demo and smoke test cover a semaphore given from a software-pended
  interrupt, priority inheritance observed as the owner's effective
  priority at release, a producer/consumer queue and a timed-out receive.
- Manual: guide chapter for milestone 2 and reference entries for the
  synchronisation API.

### Changed

- Console output is atomic per line: `k_printf` runs with interrupts masked
  so pre-empted tasks cannot interleave characters.
- `cpsie i` is followed by `isb` so a pending exception is taken before the
  next instruction instead of at a later block boundary.
