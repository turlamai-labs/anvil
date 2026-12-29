/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * RTOS profile entry: boots the board, starts the demos and runs the
 * scheduler. Nothing lives here that could live somewhere else; each
 * lesson is one file under rtos/examples/ and is listed in demos.h.
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <rtos/kernel/k_config.h>
#include <rtos/kernel/k_task.h>

#include <rtos/boards/stm32f4/board.h>
#include <rtos/examples/demos.h>

void kmain(void)
{
    hal_irq_disable();
    hal_irq_init();
    hal_board_init();
    k_printf("\n=== anvil / rtos profile ===\n");
    hal_boot_info();
    k_printf("tick=%" PRIu32 " Hz  priorities=%u  quantum=%u ticks\n", hal_tick_hz(),
             K_PRIO_LEVELS, K_SLICE_TICKS);

    demo_sched();
    demo_isr();
    demo_mutex();
    demo_queue();
    demo_event();
    demo_pool();
    demo_tickless();
    demo_timer();
    demo_freertos();
    demo_autosar();   /* never returns: calls StartOS, which starts the scheduler */

}
