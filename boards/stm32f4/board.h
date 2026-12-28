/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * STM32F4 register definitions, only what the board code needs.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define STM32_RCC_BASE 0x40023800u
#define STM32_GPIOA_BASE 0x40020000u
#define STM32_USART1_BASE 0x40011000u
#define STM32_USART2_BASE 0x40004400u
#define STM32_USART3_BASE 0x40004800u
#define STM32_DBGMCU_IDCODE (*(volatile uint32_t *)0xE0042000u)

typedef struct {
    uint32_t CR;
    uint32_t PLLCFGR;
    uint32_t CFGR;
    uint32_t CIR;
    uint32_t AHB1RSTR;
    uint32_t AHB2RSTR;
    uint32_t AHB3RSTR;
    uint32_t RESERVED0;
    uint32_t APB1RSTR;
    uint32_t APB2RSTR;
    uint32_t RESERVED1[2];
    uint32_t AHB1ENR;
    uint32_t AHB2ENR;
    uint32_t AHB3ENR;
    uint32_t RESERVED2;
    uint32_t APB1ENR;
    uint32_t APB2ENR;
} stm32_rcc_t;

#define STM32_RCC ((stm32_rcc_t *)STM32_RCC_BASE)
#define STM32_RCC_AHB1ENR_GPIOAEN (1u << 0)
#define STM32_RCC_APB1ENR_USART2EN (1u << 17)
#define STM32_RCC_APB1ENR_USART3EN (1u << 18)
#define STM32_RCC_APB2ENR_USART1EN (1u << 4)

typedef struct {
    uint32_t MODER;
    uint32_t OTYPER;
    uint32_t OSPEEDR;
    uint32_t PUPDR;
    uint32_t IDR;
    uint32_t ODR;
    uint32_t BSRR;
    uint32_t LCKR;
    uint32_t AFR[2]; /* AFR[0] = pins 0..7, AFR[1] = pins 8..15 */
} stm32_gpio_t;

#define STM32_GPIOA ((stm32_gpio_t *)STM32_GPIOA_BASE)

typedef struct {
    uint32_t SR;
    uint32_t DR;
    uint32_t BRR;
    uint32_t CR1;
} stm32_usart_t;

#define STM32_USART1 ((stm32_usart_t *)STM32_USART1_BASE)
#define STM32_USART2 ((stm32_usart_t *)STM32_USART2_BASE)
#define STM32_USART3 ((stm32_usart_t *)STM32_USART3_BASE)
#define STM32_USART_SR_TXE (1u << 7)
#define STM32_USART_CR1_UE (1u << 13)
#define STM32_USART_CR1_TE (1u << 3)

/* Console UART selection. QEMU's netduinoplus2 exposes USART1 as serial0. */
#define BOARD_CONSOLE_USART 1

/* NVIC line the demo uses for a software-pended interrupt (EXTI0). */
#define BOARD_DEMO_IRQ 6
/* A second line for the AUTOSAR demo's ISR (EXTI1), so that attaching
 * it does not replace the handler of lesson 2. */
#define BOARD_BUTTON_IRQ 7
