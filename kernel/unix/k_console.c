/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The console device: the first driver. It wraps the HAL's UART (the
 * PL011 on the board, hal/hal.h) as /dev/console, so that a program's
 * write goes out the same port as the kernel's own messages, but as
 * plain bytes: no "[unix  ]" prefix, no newline added. What a program
 * writes is what the user sees.
 *
 * Reading is not there yet: the HAL has no key input (the board's UART
 * receive path comes with the hardware milestone). A read returns 0
 * bytes, which a program takes as end of file.
 */

#include <hal/hal.h>

#include <kernel/unix/k_dev.h>

static uint32_t console_read(uint8_t *buf, uint32_t n)
{
    (void)buf;
    (void)n;
    return 0u;
}

static uint32_t console_write(const uint8_t *buf, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        hal_console_putc((char)buf[i]);
    }
    return n;
}

static const struct k_dev s_console = {
    .name = "console",
    .read = console_read,
    .write = console_write,
};

void k_console_init(void)
{
    k_dev_register(&s_console);
}
