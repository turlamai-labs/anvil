/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Board support for the BCM2836 (QEMU `raspi2`): quad Cortex-A7, the same
 * core as the i.MX6ULL. Only the serial console and the free-running system
 * timer are used in this milestone.
 */

#include <inttypes.h>

#include <hal/hal.h>

#define BCM2836_PERI_BASE 0x3F000000u

/* PL011 UART (serial0 in QEMU) */
#define UART0_BASE (BCM2836_PERI_BASE + 0x201000u)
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

/* System timer: 1 MHz free-running counter */
#define SYSTMR_CLO (*(volatile uint32_t *)(BCM2836_PERI_BASE + 0x3004u))

#define BOARD_CPU_HZ 1000000u
#define BOARD_UART_BAUD 115200u

void hal_board_init(void)
{
    UART_CR = 0;
    UART_ICR = 0x7FFu;
    /* 3 MHz reference clock / (16 * 115200) = 1.627 -> IBRD=1, FBRD=40 */
    UART_IBRD = 1;
    UART_FBRD = 40;
    UART_LCRH = (3u << 5) | (1u << 4); /* 8 data bits, FIFOs enabled */
    UART_CR = UART_CR_UARTEN | UART_CR_TXE | UART_CR_RXE;
}

void hal_console_putc(char c)
{
    while (UART_FR & UART_FR_TXFF) {
    }
    UART_DR = (uint8_t)c;
}

uint32_t hal_tick_hz(void)
{
    return 1000u;
}

uint32_t hal_millis(void)
{
    return SYSTMR_CLO / (BOARD_CPU_HZ / 1000u);
}

void hal_boot_info(void)
{
    uint32_t midr = 0;
    __asm volatile("mrc p15, 0, %0, c0, c0, 0" : "=r"(midr));
    uint32_t mpidr = 0;
    __asm volatile("mrc p15, 0, %0, c0, c0, 5" : "=r"(mpidr));
    k_printf("cpu    : implementer 0x%02" PRIx32 " part 0x%03" PRIx32 " r%" PRIu32 "p%" PRIu32
             ", core %" PRIu32 "\n",
             (midr >> 24) & 0xFFu, (midr >> 4) & 0xFFFu, (midr >> 20) & 0xFu, midr & 0xFu,
             mpidr & 0xFFu);
    k_printf("board  : BCM2836 (QEMU raspi2b) / Cortex-A7\n");
    k_printf("timer  : 1 MHz system timer, uart %" PRIu32 " baud\n", (uint32_t)BOARD_UART_BAUD);
}
