/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Unix profile entry. Milestone M1 only proves the Cortex-A boot path: the
 * kernel identifies the CPU and reports uptime. Page tables, processes and
 * system calls arrive in M4/M5 (see docs/ROADMAP.md).
 */

#include <inttypes.h>

#include <hal/hal.h>

void kmain(void)
{
    hal_irq_disable();
    hal_board_init();
    k_printf("\n=== turlamai-os / unix profile ===\n");
    hal_boot_info();
    uint32_t sctlr = 0;
    __asm volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
    k_printf("sctlr  : %#" PRIx32 " (MMU %s, caches %s)\n", sctlr, (sctlr & 1u) ? "on" : "off",
             (sctlr & (1u << 2)) ? "on" : "off");

    uint32_t last = hal_millis();
    uint32_t seconds = 0;
    for (;;) {
        uint32_t now = hal_millis();
        if (now - last >= 1000u) {
            last += 1000u;
            seconds++;
            k_printf("[unix  ] uptime %" PRIu32 " s\n", seconds);
        }
    }
}
