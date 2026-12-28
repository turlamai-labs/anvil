/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * STM32F4 board support: runs from the 16 MHz HSI without the PLL so that
 * the kernel starts with a deterministic clock and no clock-tree driver.
 *
 * Console: selected by BOARD_CONSOLE_USART in board.h. USART1 (PA9/PA10) is
 * the QEMU serial0 and the most common choice on real boards; USART2
 * (PA2/PA3) and USART3 (PB10/PB11 on port B) are alternatives. All three use
 * alternate function 7.
 */

#include <inttypes.h>

#include <hal/arm-m/arm-m.h>
#include <hal/hal.h>
#include <boards/stm32f4/board.h>

#define BOARD_CPU_HZ 16000000u
#define BOARD_UART_BAUD 115200u
#define BOARD_TICK_HZ 1000u

typedef struct {
    stm32_usart_t *regs;
    bool on_apb2;       /* USART1 is on APB2; USART2/3 on APB1 */
    uint32_t enr_bit;   /* RCC enable bit for the USART */
    uint32_t moder_mask;
    uint32_t moder_value;
    uint32_t afr_index;
    uint32_t afr_mask;
    uint32_t afr_value;  /* AF7 (USART) nibbles at the TX/RX pin positions */
    uint32_t ospeedr_mask;
} console_cfg_t;

/* TX/RX pins: USART1 PA9/PA10, USART2 PA2/PA3, USART3 PA10/PA11. All on
 * GPIOA so one driver covers them. */
static const console_cfg_t k_console_cfgs[] = {
    {STM32_USART1, true, STM32_RCC_APB2ENR_USART1EN, (3u << 18) | (3u << 20), (2u << 18) | (2u << 20),
     1, (0xFu << 4) | (0xFu << 8), (7u << 4) | (7u << 8), (3u << 18) | (3u << 20)},
    {STM32_USART2, false, STM32_RCC_APB1ENR_USART2EN, (3u << 4) | (3u << 6), (2u << 4) | (2u << 6), 0,
     (0xFu << 8) | (0xFu << 12), (7u << 8) | (7u << 12), (3u << 4) | (3u << 6)},
    {STM32_USART3, false, STM32_RCC_APB1ENR_USART3EN, (3u << 20) | (3u << 22), (2u << 20) | (2u << 22),
     1, (0xFu << 8) | (0xFu << 12), (7u << 8) | (7u << 12), (3u << 20) | (3u << 22)},
};
#define CONSOLE (&k_console_cfgs[BOARD_CONSOLE_USART - 1])

void hal_board_init(void)
{
    const console_cfg_t *c = CONSOLE;

    /* Clocks for the GPIO port and the console USART (APB1 = APB2 = HSI / 1 = 16 MHz). */
    STM32_RCC->AHB1ENR |= STM32_RCC_AHB1ENR_GPIOAEN;
    if (c->on_apb2) {
        STM32_RCC->APB2ENR |= c->enr_bit;
    } else {
        STM32_RCC->APB1ENR |= c->enr_bit;
    }

    /* TX and RX pins as alternate function 7 (USART), high speed. */
    uint32_t moder = STM32_GPIOA->MODER;
    moder = (moder & ~c->moder_mask) | c->moder_value;
    STM32_GPIOA->MODER = moder;
    uint32_t afr = STM32_GPIOA->AFR[c->afr_index];
    afr = (afr & ~c->afr_mask) | c->afr_value;
    STM32_GPIOA->AFR[c->afr_index] = afr;
    STM32_GPIOA->OSPEEDR |= c->ospeedr_mask;

    c->regs->BRR = (BOARD_CPU_HZ + BOARD_UART_BAUD / 2u) / BOARD_UART_BAUD;
    c->regs->CR1 = STM32_USART_CR1_UE | STM32_USART_CR1_TE;

    hal_time_init(BOARD_CPU_HZ, BOARD_TICK_HZ);
}

void hal_console_putc(char c)
{
    while ((CONSOLE->regs->SR & STM32_USART_SR_TXE) == 0) {
    }
    CONSOLE->regs->DR = (uint8_t)c;
}

uint32_t hal_tick_hz(void)
{
    return BOARD_TICK_HZ;
}

void hal_boot_info(void)
{
    uint32_t cpuid = *(volatile uint32_t *)0xE000ED00u;
    uint32_t part = (cpuid >> 4) & 0xFFFu;
    uint32_t rev = cpuid & 0xFu;
    uint32_t dev = STM32_DBGMCU_IDCODE & 0xFFFu;
    k_printf("cpu    : Cortex-M%u r%" PRIu32 "p%" PRIu32 " (part 0x%03" PRIx32 ")\n",
             part == 0xC24u ? 4u : 3u, (cpuid >> 20) & 0xFu, rev, part);
    k_printf("board  : STM32F4 (DBGMCU id 0x%03" PRIx32 "; 0x413 = F405/F407, 0 = QEMU)\n", dev);
    k_printf("clock  : %" PRIu32 " Hz HSI, console USART%d at %" PRIu32 " baud\n",
             (uint32_t)BOARD_CPU_HZ, BOARD_CONSOLE_USART, (uint32_t)BOARD_UART_BAUD);
}
