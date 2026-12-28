/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Unix profile entry. Milestone M2 gave the Cortex-A port its interrupt
 * path; milestone M3 gives it translation: the board describes its memory
 * (hal/mmu.h), the HAL maps it and turns the MMU on before anything else
 * runs, and the last lines of this file show what that buys: a read of an
 * address nothing lives at becomes a fault that names the address, instead
 * of a silent access to whatever the bus happens to decode there.
 *
 * Lines the smoke test asserts:
 *   [unix  ] 10 ticks = 1 s
 *   [unix  ] SGI 0 pended from thread mode
 *   [unix  ] SGI 0 handled
 *   [unix  ] uptime 3 s
 *   [unix  ] mmu on: 130 sections
 *   PANIC: data abort: pc=... far=0x30000000 section translation fault
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <hal/mmu.h>

#define DEMO_SGI 0u

/* Nothing is mapped here: RAM starts at 0x40000000 and the peripherals sit
 * below 0x10000000. */
#define UNMAPPED_ADDRESS 0x30000000u

static volatile uint32_t s_ticks;
static volatile uint32_t s_sgis;

/* The kernel's tick: every later milestone (timer queues, pre-emption)
 * hangs off this counter. */
void hal_tick_isr(void)
{
    s_ticks++;
}

static void sgi_isr(void)
{
    s_sgis++;
}

void kmain(void)
{
    hal_irq_disable();
    hal_board_init();
    k_printf("\n=== anvil / unix profile ===\n");
    hal_boot_info();
    k_printf("tick   : %" PRIu32 " Hz from the generic timer, sgi %u for the demo\n",
             hal_tick_hz(), DEMO_SGI);

    hal_irq_init();
    hal_irq_attach(DEMO_SGI, sgi_isr);
    hal_irq_enable();

    uint32_t reported = 0;
    bool pended = false;
    bool handled = false;
    for (;;) {
        hal_wait_for_interrupt();
        /* Every report is written from thread mode, never from a handler. */
        if (s_ticks >= 10u && reported == 0u) {
            reported = 10u;
            k_printf("[unix  ] 10 ticks = 1 s\n");
        }
        if (s_ticks >= 20u && !pended) {
            pended = true;
            k_printf("[unix  ] SGI %u pended from thread mode\n", DEMO_SGI);
            hal_irq_pend(DEMO_SGI);
        }
        if (s_sgis != 0u && !handled) {
            handled = true;
            k_printf("[unix  ] SGI %u handled\n", DEMO_SGI);
        }
        if (s_ticks >= 30u) {
            k_printf("[unix  ] uptime %" PRIu32 " s\n", s_ticks / hal_tick_hz());
            k_printf("[unix  ] mmu on: %u sections\n", hal_mmu_sections());
            k_printf("[unix  ] reading %#" PRIx32 ", which nothing maps\n",
                     (uint32_t)UNMAPPED_ADDRESS);
            /* The handler in hal/arm-a/arm-a.c reports the address and
             * stops; it never comes back here. */
            uint32_t wild = *(volatile uint32_t *)UNMAPPED_ADDRESS;
            k_printf("[unix  ] no fault, read %" PRIu32 "\n", wild);
            for (;;) {
                hal_wait_for_interrupt();
            }
        }
    }
}
