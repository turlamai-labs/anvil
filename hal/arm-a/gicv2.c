/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * GICv2 driver: register access for hal/gicv2.h. See that header for the
 * model; this file is the register map and nothing else.
 */

#include <inttypes.h>

#include <hal/gicv2.h>

#include <hal/hal.h>

/* Distributor registers, byte offsets. */
#define GICD_CTLR 0x000u
#define GICD_TYPER 0x004u
#define GICD_ISENABLER 0x100u
#define GICD_ICENABLER 0x180u
#define GICD_ISPENDR 0x200u
#define GICD_IPRIORITYR 0x400u
#define GICD_ITARGETSR 0x800u
#define GICD_ICFGR 0xC00u
#define GICD_SGIR 0xF00u

/* CPU interface registers. */
#define GICC_CTLR 0x000u
#define GICC_PMR 0x004u
#define GICC_IAR 0x00Cu
#define GICC_EOIR 0x010u

#define PPI_END 32u
#define SPI_PRIO 0xA0u
#define SGI_PPI_PRIO 0x80u

static volatile uint32_t *s_dist;
static volatile uint32_t *s_cpu;
static void (*s_handlers[HAL_GIC_MAX_IRQ])(void);

static inline uint32_t rd(volatile uint32_t *base, uint32_t off)
{
    return base[off / 4u];
}

static inline void wr(volatile uint32_t *base, uint32_t off, uint32_t v)
{
    base[off / 4u] = v;
}

void hal_gic_init(uintptr_t dist_base, uintptr_t cpu_base)
{
    s_dist = (volatile uint32_t *)dist_base;
    s_cpu = (volatile uint32_t *)cpu_base;

    /* Both halves off while the tables are written. */
    wr(s_dist, GICD_CTLR, 0);
    wr(s_cpu, GICC_CTLR, 0);

    /* GICD_TYPER: lines implemented = (ITLinesNumber + 1) * 32. */
    uint32_t lines = ((rd(s_dist, GICD_TYPER) & 0x1Fu) + 1u) * 32u;
    if (lines > HAL_GIC_MAX_IRQ) {
        lines = HAL_GIC_MAX_IRQ;
    }

    for (uint32_t i = 0; i < lines; i++) {
        /* Priority registers hold four lines each, one byte per line. */
        uint32_t shift = (i % 4u) * 8u;
        uint32_t addr = GICD_IPRIORITYR + (i / 4u) * 4u;
        uint32_t prio = (i < PPI_END) ? SGI_PPI_PRIO : SPI_PRIO;
        wr(s_dist, addr, (rd(s_dist, addr) & ~(0xFFu << shift)) | (prio << shift));
        if (i >= PPI_END) {
            /* Target registers: one bit per core per line; core 0 only.
             * SGI and PPI targets are fixed by the hardware. */
            addr = GICD_ITARGETSR + (i / 4u) * 4u;
            wr(s_dist, addr, rd(s_dist, addr) | (1u << shift));
        }
    }

    /* Every line at priority 0xA0 or 0x80 must pass the mask: 0xFF is
     * the lowest priority, so everything passes. */
    wr(s_cpu, GICC_PMR, 0xFFu);
    wr(s_dist, GICD_CTLR, 1u);
    wr(s_cpu, GICC_CTLR, 1u);
}

void hal_gic_attach(unsigned irq, void (*handler)(void))
{
    if (irq >= HAL_GIC_MAX_IRQ) {
        hal_panic("hal_gic_attach: INTID %u out of range", irq);
    }
    s_handlers[irq] = handler;
    /* Set-enable registers: one bit per line, 32 lines per register. */
    wr(s_dist, GICD_ISENABLER + (irq / 32u) * 4u, 1u << (irq % 32u));
}

void hal_gic_set_edge(unsigned irq)
{
    if (irq >= HAL_GIC_MAX_IRQ) {
        hal_panic("hal_gic_set_edge: INTID %u out of range", irq);
    }
    /* Configuration registers: two bits per line, 16 lines per register;
     * the second bit is 1 for edge-triggered. The distributor latches
     * an edge, so the interrupt stays pending until acknowledged even
     * if the device drops its line first. */
    uintptr_t addr = GICD_ICFGR + (irq / 16u) * 4u;
    uint32_t v = rd(s_dist, addr);
    v |= 2u << ((irq % 16u) * 2u);
    wr(s_dist, addr, v);
}

void hal_gic_pend(unsigned irq)
{
    if (irq >= HAL_GIC_MAX_IRQ) {
        hal_panic("hal_gic_pend: INTID %u out of range", irq);
    }
    if (irq < 16u) {
        /* GICD_SGIR: target-list filter 0 (use the list), target list
         * bit 0 (core 0), SGI number. */
        wr(s_dist, GICD_SGIR, (1u << 16) | irq);
    } else {
        wr(s_dist, GICD_ISPENDR + (irq / 32u) * 4u, 1u << (irq % 32u));
    }
}

void hal_gic_dispatch(void)
{
    uint32_t iar = rd(s_cpu, GICC_IAR);
    uint32_t id = iar & 0x3FFu;
    if (id == HAL_GIC_SPURIOUS) {
        return;
    }
    void (*handler)(void) = s_handlers[id];
    if (handler != NULL) {
        handler();
    } else {
        hal_panic("GIC: INTID %" PRIu32 " has no handler", id);
    }
    /* EOIR wants the INTID, and for an SGI also the CPUID from IAR. */
    wr(s_cpu, GICC_EOIR, (iar & 0x1C00u) | id);
}
