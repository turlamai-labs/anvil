/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Unix profile entry. Milestone M2: the Cortex-A port grows the one thing
 * every later milestone needs, the interrupt path. The board starts the
 * generic timer, hal_irq_init binds its line to the HAL's time base, and
 * the kernel below implements hal_tick_isr(), the same contract the RTOS
 * profile honours on SysTick. A software-generated interrupt shows the
 * GIC's SGI path, the one a core uses to poke another core.
 *
 * Lines the smoke test asserts:
 *   [unix  ] 10 ticks = 1 s
 *   [unix  ] SGI 0 pended from thread mode
 *   [unix  ] SGI 0 handled
 *   [unix  ] uptime 3 s
 */

#include <inttypes.h>

#include <hal/hal.h>

#define DEMO_SGI 0u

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
            for (;;) {
                hal_wait_for_interrupt();
            }
        }
    }
}
