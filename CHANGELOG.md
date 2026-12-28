# Changelog

All notable changes to Anvil are recorded here. The format is based on
[Keep a Changelog](https://keepachangelog.com/).

## [Unreleased]

### Added

- RTOS: `compat/autosar`, the AUTOSAR OS (ISO 17356-3) API on top of
  the kernel: tasks declared with `OS_TASK_DEF`/`TASK` and activated,
  terminated, chained; events for extended tasks; resources (kernel
  priority inheritance behind the standard's ceiling); counters and
  alarms (single-shot and periodic, expiring from the tick hook);
  spinlocks with the standard's deadlock checks; the three
  interrupt-control pairs; `StartOS`/`ShutdownOS` and the startup,
  shutdown and error hooks. Configuration is an X-macro block written
  the way a generator would emit it. No schedule tables, no multiple
  activations, no per-switch hooks.
- Kernel: `k_sched_set_tick_hook`, the one hook the kernel has; the
  AUTOSAR layer runs its alarms from it.
- Board: `BOARD_BUTTON_IRQ` (EXTI1) for a second ISR in the demos.
- Manual: a milestone 4 chapter with the service-to-primitive mapping
  table, the list of what the port leaves out and why, and the
  reference for every service and configuration macro.
- RTOS: `compat/freertos`, the FreeRTOS API on top of the kernel:
  `xTaskCreateStatic`, `vTaskDelay`, `vTaskDelete`, nested
  `taskENTER_CRITICAL`, `xQueueCreateStatic`/`xQueueSend`/`xQueueReceive`
  (copying semantics rebuilt from two semaphores and a ring),
  `xSemaphoreCreate{Binary,Counting,Mutex}Static` with `xSemaphoreTake`
  and `xSemaphoreGive`, and the event group calls, each with its
  `FromISR` variant. Only static allocation; no recursive mutex.
- `lib/string.h` declares the freestanding string helpers.
- Manual: a milestone 3 chapter with the FreeRTOS-to-anvil mapping table
  and the reference entries for the compatibility layer.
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

- `K_MAX_TASKS` is 24 (was 16): the FreeRTOS lesson adds five tasks.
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
