# What we deliberately left out

This project has no historical baggage to carry. Everything below is either a
legacy wart or a design that made sense once and does not anymore. We do not
implement it in the kernels; where it matters for understanding real-world
systems, the guide explains it in a "history" box.

## Language and ABI

- **Pre-C23 C.** K&R function declarations, implicit `int`, `register`,
  trigraphs, old-style casts that silently drop qualifiers. We compile with
  `-std=c2x -Wall -Wextra -Werror`.
- **Compiler extensions as a habit.** `__attribute__((weak))` is the only
  one we rely on, for HAL defaults that a port may override. No builtins for
  bit tricks: the scheduler's priority scan is a plain loop.
- **`long` as "the 32-bit type".** The public API uses `<stdint.h>` types
  and `<inttypes.h>` format macros, so the same code compiles on an ABI where
  `uint32_t` is `unsigned long`.

## Kernel design

- **Heap allocation inside the kernel.** Every task, stack and pool is
  static and caller-owned. `k_task_create` takes a stack, not a size.
- **x86, real mode, 16-bit, 8-bit.** The targets are ARMv7E-M (Cortex-M4)
  and ARMv7-A (Cortex-A7). Other ISAs arrive as new `hal/` ports, not as
  `#ifdef` in `kernel/`.
- **Cooperative-only scheduling.** The RTOS is pre-emptive from day one;
  yielding is an optimisation, not the scheduling model.
- **Board conditionals in the kernel.** All CPU and board code lives in
  `hal/` and `boards/`. `kernel/` contains no inline assembly and no
  register addresses.
- **Recursive mutexes.** A task that locks a mutex it already holds panics.
  Recursion hides a design mistake; the guide explains why real kernels
  offer it anyway.
- **`...FromISR` twins of every call.** A give never blocks, so it is safe
  from interrupt context by construction and needs no second name. Calls
  that block refuse to run from an interrupt handler. The FreeRTOS
  compatibility layer adds the twin names because its readers expect them.
- **One vector per interrupt line.** On Cortex-M every external line enters
  the same C function and dispatches through a registered handler, so a
  port needs no generated vector table.

## Build system

- **make, cmake, autotools, shell scripts.** `tools/build.rkt` is the only
  build entry point: it compiles, links, runs QEMU and runs the smoke tests.
- **Generated header soup.** Configuration is one header per kernel
  (`k_config.h`) plus one per board.

## Where legacy is allowed

The `compat/` layers are the one place history is welcome. Every
FreeRTOS or POSIX function there carries a comment explaining the wart it
reproduces and why. That keeps the kernels clean and still teaches readers
what they will meet in industry.

The FreeRTOS layer reproduces these and no others:

- **Heap allocation in the API.** `xTaskCreate`, `xQueueCreate` and the
  other `Create` functions do not exist; only the `...Static` variants do,
  as in FreeRTOS with `configSUPPORT_DYNAMIC_ALLOCATION` set to 0.
- **Priorities that count upwards.** FreeRTOS gives idle priority 0 and
  higher numbers to more important tasks. The layer converts; the demo
  shows how easily the flip is got wrong.
- **One handle type for semaphore and mutex.** `xSemaphoreTake` looks at a
  kind field at run time. The kernel keeps `k_sem` and `k_mutex` apart.
- **Queues that copy.** FreeRTOS copies `item_size` bytes on every send.
  The layer rebuilds that from two semaphores and a ring over a kernel
  queue that passes pointers.
- **`...FromISR` twins.** Every one of them sets
  `pxHigherPriorityTaskWoken` to false, because a wake from an interrupt
  already pends the context switch.

It does not reproduce a recursive mutex: `xSemaphoreTake` on a mutex the
caller holds panics, exactly as `k_mutex_lock` does.
