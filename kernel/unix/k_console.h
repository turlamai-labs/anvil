/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The console driver's registration, so that the kernel's start-up
 * (examples/unix/main.c) can mount it without including the driver's
 * internals.
 */

#pragma once

/* Registers the console as the device "console" (under /dev). */
void k_console_init(void);
