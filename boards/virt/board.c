/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * QEMU `virt` (32-bit) memory map, the parts this board uses:
 *
 *   0x08000000  GICv2 distributor
 *   0x08010000  GICv2 CPU interface
 *   0x09000000  PL011 UART (serial0)
 *   0x40000000  RAM, 128 MB by default; the kernel is linked at 0x40080000
 *
 * The PL011 needs no baud setup under QEMU: it is configured at reset and
 * the clock is whatever the model says it is. The registers are written
 * anyway so that the same code runs on a real board, where the divisor is
 * the only board-specific value.
 */

#include <inttypes.h>

#include <hal/arm-a/arm-a.h>
#include <hal/gicv2.h>
#include <hal/hal.h>
#include <hal/mmu.h>


#define GICD_BASE 0x08000000u
#define GICC_BASE 0x08010000u
#define UART0_BASE 0x09000000u
#define RAM_BASE 0x40000000u
#define RAM_SIZE (128u * 1024u * 1024u)

/* Ticks per second of the unix profile's tick. */
#define BOARD_TICK_HZ 10u

#define UART_DR (*(volatile uint32_t *)(UART0_BASE + 0x00u))
#define UART_FR (*(volatile uint32_t *)(UART0_BASE + 0x18u))
#define UART_IBRD (*(volatile uint32_t *)(UART0_BASE + 0x24u))
#define UART_FBRD (*(volatile uint32_t *)(UART0_BASE + 0x28u))
#define UART_LCRH (*(volatile uint32_t *)(UART0_BASE + 0x2Cu))
#define UART_CR (*(volatile uint32_t *)(UART0_BASE + 0x30u))
#define UART_ICR (*(volatile uint32_t *)(UART0_BASE + 0x44u))
#define UART_FR_TXFF (1u << 5)
#define UART_CR_UARTEN (1u << 0)
#define UART_CR_TXE (1u << 8)
#define UART_CR_RXE (1u << 9)

/* The board's memory map, in the order every Cortex-A board brings it up:
 * describe what exists, then turn translation on, then touch anything. */
static void map_memory(void)
{
    hal_mmu_map_ram(RAM_BASE, RAM_SIZE);
    hal_mmu_map_dev(GICD_BASE, 0x100000u);
    hal_mmu_map_dev(UART0_BASE, 0x100000u);
    hal_mmu_enable();
}

void hal_board_init(void)
{
    map_memory();
    UART_CR = 0;
    UART_ICR = 0x7FFu;
    /* QEMU ignores the divisor; a real PL011 wants clock / (16 * baud). */
    UART_IBRD = 1;
    UART_FBRD = 0;
    UART_LCRH = (3u << 5) | (1u << 4); /* 8 data bits, FIFOs enabled */
    UART_CR = UART_CR_UARTEN | UART_CR_TXE | UART_CR_RXE;
    /* The tick source is started here; hal_irq_init binds its line. */
    arm_a_timer_start(BOARD_TICK_HZ);
}

void hal_board_irq_init(void)
{
    hal_gic_init(GICD_BASE, GICC_BASE);
}

void hal_console_putc(char c)
{
    while (UART_FR & UART_FR_TXFF) {
    }
    UART_DR = (uint8_t)c;
}

uint32_t hal_tick_hz(void)
{
    return BOARD_TICK_HZ;
}

uint32_t hal_millis(void)
{
    uint64_t ms = arm_a_cntvct() / (arm_a_cntfrq() / 1000u);
    return (uint32_t)ms;
}

void hal_boot_info(void)
{
    uint32_t midr = arm_a_midr();
    k_printf("cpu    : implementer 0x%02" PRIx32 " part 0x%03" PRIx32 " r%" PRIu32 "p%" PRIu32
             ", core %" PRIu32 "\n",
             (midr >> 24) & 0xFFu, (midr >> 4) & 0xFFFu, (midr >> 20) & 0xFu, midr & 0xFu,
             arm_a_mpidr() & 0xFFu);
    k_printf("board  : QEMU virt (GICv2, PL011, generic timer) / i.MX6ULL class\n");
    k_printf("timer  : generic counter %" PRIu32 " Hz\n", arm_a_cntfrq());
    k_printf("mmu    : %s, %" PRIu32 " sections of 1 MB, L1 table at %#" PRIx32 "\n",
             hal_mmu_on() ? "on" : "off", (uint32_t)hal_mmu_sections(), arm_a_ttbr0());
}
