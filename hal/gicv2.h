/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * ARM Generic Interrupt Controller, version 2 (GICv2).
 *
 * On a Cortex-M the interrupt controller is part of the CPU and the NVIC
 * names are in the architecture manual. On a Cortex-A the CPU only has one
 * IRQ line and a "please take this interrupt" signal; everything else is a
 * separate device, and the ARM answer is the GIC. The i.MX6ULL has a GIC-400,
 * which is a GICv2; QEMU's `virt` machine has one too.
 *
 * The model in one paragraph. Interrupts are numbered 0 to 1019 as INTIDs.
 * 0 to 15 are software generated interrupts (SGIs), written into a register
 * to signal a core. 16 to 31 are private peripheral interrupts (PPIs), one
 * per core: the generic timer, the PMU. 32 and up are shared peripheral
 * interrupts (SPIs), which is where the UART, the SD/MMC host and every
 * other device lives. The GIC has two halves: the distributor, shared by
 * all cores, which decides which INTID goes to which core; and one CPU
 * interface per core, which the core talks to: "give me the highest priority
 * pending interrupt" (IAR), then "I am done" (EOIR).
 *
 * This driver routes everything to core 0, gives every line the same
 * priority, and keeps a table of handlers, one per INTID, the way the NVIC
 * port does. Priority preemption of handlers is not implemented: the CPU's
 * I bit is set for the whole handler.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* INTIDs this driver can route. The architecture allows 1020; 256 covers
 * every board this kernel targets and keeps the handler table small. */
#define HAL_GIC_MAX_IRQ 256u

/* INTID the CPU interface reports when there is nothing to acknowledge. */
#define HAL_GIC_SPURIOUS 1023u

/* Enables the distributor and the CPU interface of the calling core.
 * Every SPI is targeted at core 0 with priority 0xA0; SGI and PPI lines
 * get 0x80 (higher, lower number means higher priority). */
void hal_gic_init(uintptr_t dist_base, uintptr_t cpu_base);

/* Routes `irq` to its handler on core 0 and enables the line. */
void hal_gic_attach(unsigned irq, void (*handler)(void));

/* Makes `irq` edge-triggered: the distributor latches the assertion and
 * holds it pending until the CPU acknowledges it. */
void hal_gic_set_edge(unsigned irq);

/* Makes `irq` pending exactly as a device assertion would. For an SGI this
 * writes the software interrupt register; for a SPI it sets the pending
 * bit, which a level-sensitive device never does on its own. */
void hal_gic_pend(unsigned irq);

/* Reads the acknowledge register, calls the handler, writes the end of
 * interrupt register. Called with the CPU's IRQ line masked. */
void hal_gic_dispatch(void);
