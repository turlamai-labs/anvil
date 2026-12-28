# Roadmap

Each milestone ends with a working image under QEMU, a smoke test in
`tools/build.rkt test`, and a chapter draft in `docs/`. Hardware bring-up
milestones additionally require a run on the real board.

## RTOS profile (Cortex-M4, STM32F4)

| Milestone | Scope | Status |
|---|---|---|
| M1 | Boot, HAL, SysTick, static task pool, fixed-priority pre-emptive scheduler with round-robin time slicing, PendSV context switch with FPU save | done |
| M2 | Counting semaphores, mutexes with priority inheritance, queues, event groups, fixed-size memory pools, interrupt registration and ISR-safe gives | done |
| M3 | `compat/freertos`: FreeRTOS-compatible API layer; guide chapter mapping every API to its FreeRTOS counterpart | done |
| M4 | AUTOSAR OS mapping (Tasks, ISRs, Alarms, Schedule Tables, Spinlocks, OS-Application protection) as a guide chapter with examples on top of M2 primitives | next |
| M5 | Power: tickless idle, sleep/wake hooks, low-power timer driver | planned |
| H1 | Hardware bring-up on STM32F4: clock tree (PLL), USART, SysTick timing measured against a logic analyzer or the system timer | planned |

## Unix profile (Cortex-A7, i.MX6ULL)

| Milestone | Scope | Status |
|---|---|---|
| M1 | Boot on Cortex-A7, per-mode stacks, VBAR vectors, exception stubs, PL011 console, system timer | done |
| M2 | GICv2 driver, generic timer IRQ, IRQ registration API | next |
| M3 | Page tables (short-descriptor LPAE-free), identity map, kernel/user split, MMU on, caches on | planned |
| M4 | Kernel threads, user mode, system call entry/exit | planned |
| M5 | Processes, ELF loader, fork/exec/exit/wait | planned |
| M6 | VFS, a read-only ROM filesystem, a character device driver model (Linux `file_operations` style) | planned |
| M7 | `compat/posix`: pthread subset, epoll, mmap; guide chapter mapping each to Linux | planned |
| H1 | Hardware bring-up on i.MX6ULL: U-Boot `bootz`, i.MX UART driver, GIC, generic timer, SDRAM already configured by U-Boot | planned |

## Shared

| Item | Status |
|---|---|
| `tools/build.rkt`: build, run, test, clean | done |
| `tools/build.rkt check`: include layering and no-asm rules, run by `test` | done |
| GitHub Actions CI (build + QEMU smoke test on Linux) | done |
| Scribble manual skeleton (guide + reference) | done |
| Guide chapters per milestone | RTOS M1 to M3 done; Unix pending |
