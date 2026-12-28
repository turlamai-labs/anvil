# ADR 0002: Hardware targets and their QEMU stand-ins

Status: accepted

## Context

The kernels must run on real boards, not only under an emulator. Development
still happens mostly under QEMU, so the emulator target should expose the
same CPU core as the real board, with the board-level drivers validated on
the real hardware.

## Decision

| Profile | CPU | QEMU machine | Real board |
|---|---|---|---|
| rtos | Cortex-M4 (ARMv7E-M, FPU) | `netduinoplus2` (STM32F405) | STM32F4 series |
| unix | Cortex-A7 (ARMv7-A, MMU, GICv2) | `virt` (GICv2, generic timer, PL011) | i.MX6ULL |

Amended at milestone 2 (unix). The unix profile first booted on
`raspi2b` (BCM2836). The Pi's interrupt controller is specific to that
board, so its driver would have taught nothing that transfers to the
i.MX6ULL, whose controller is a GIC-400. QEMU's `virt` machine has a
GICv2, the ARM generic timer and a PL011, which is the same set the real
board has, so the interrupt path is now written once and tested on both.
The `rtos` row is unchanged.

Notes from bring-up:

- QEMU's `stm32f405_soc` connects `serial_hd(0)` to USART1, so the console
  defaults to USART1 (PA9/PA10). The board file selects the console with
  one table entry; USART2 and USART3 are also wired.
- QEMU does not model GPIO or DBGMCU on the STM32F405; the board code writes
  the right registers anyway, and `hal_boot_info` prints the DBGMCU id so a
  QEMU run (0) is distinguishable from a real chip (0x413).
- QEMU names the Pi 2 machine `raspi2b` in version 11; older versions call
  it `raspi2`. (Milestone 1 only; see the amendment above.)
- QEMU's `virt` machine reports a generic-timer frequency of 62.5 MHz.
  The board reads CNTFRQ and derives the tick from it, so the same code
  runs on the i.MX6ULL's 24 MHz timer without a constant to change.
- The RTOS runs from the 16 MHz HSI without the PLL. Clock-tree setup is a
  hardware bring-up task (ROADMAP H1), not a boot requirement.

## Consequences

- Code that depends on the CPU core (context switch, MMU, GIC) can be
  developed and tested under QEMU.
- Only board-level drivers (UART pins, clocks, DDR, boot ROM) need real
  hardware to validate, and they live in `boards/<board>/`.
