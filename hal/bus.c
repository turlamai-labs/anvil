/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Board hooks for devices a driver in the kernel binds to. The defaults
 * say the board has none: a board that has them defines the functions
 * itself, which replaces the weak ones here (the linker picks the
 * strong definition).
 */

#include <hal/hal.h>

__attribute__((weak)) uintptr_t hal_board_virtio_mmio(unsigned index)
{
    (void)index;
    return 0u;
}
