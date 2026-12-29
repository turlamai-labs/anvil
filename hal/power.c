/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Power hooks around the sleep instruction. A board that can go deeper
 * than the sleep the instruction enters overrides both; the defaults do
 * nothing, which is the sleep mode Cortex-M enters on WFI by itself.
 */

#include <hal/hal.h>

__attribute__((weak)) void hal_board_sleep(void)
{
}

__attribute__((weak)) void hal_board_wake(void)
{
}
