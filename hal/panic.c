/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Fatal error path. Architecture neutral: it only needs the HAL.
 */

#include <stdarg.h>

#include <hal/hal.h>

void hal_panic(const char *fmt, ...)
{
    va_list ap;
    hal_irq_disable();
    k_printf("\n\nPANIC: ");
    va_start(ap, fmt);
    kv_printf(fmt, ap);
    va_end(ap);
    k_printf("\n");
    for (;;) {
        hal_wait_for_interrupt();
    }
}
