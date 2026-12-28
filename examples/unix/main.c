/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Unix profile entry. Milestone M2 gave the Cortex-A port its interrupt
 * path, M3 turned the MMU on (the kernel has run at its high-half address
 * since the bootstrap in hal/arm-a/startup.S), and M4 runs a program in
 * user mode: user_hello.c, linked at a user address and mapped by a table
 * of its own. The kernel's side of the program's system calls is below.
 *
 * The program runs twice. With arg 0 it reads the kernel's text; the read
 * faults, the HAL reports the address and stops the program, and the
 * kernel continues, which is the whole point of the two halves. With arg
 * 1 it exits through the system call.
 *
 * Milestone 5 adds kernel threads (kernel/unix/k_thread.c): the lesson
 * runs three threads that print and yield, and the user program from a
 * thread of its own, under a cooperative round-robin scheduler.
 *
 * Lines the smoke test asserts:
 *   [unix  ] 10 ticks = 1 s
 *   [unix  ] SGI 0 pended from thread mode
 *   [unix  ] SGI 0 handled
 *   [unix  ] uptime 3 s
 *   [unix  ] mmu on: 130 sections
 *   [unix  ] thread ping: round 1 (ping)
 *   [unix  ] thread zoom: round 3 (zoom)
 *   [unix  ] user says: hello from user mode
 *   user fault: data abort: pc=... far=0xc0081000 section permission fault
 *   [unix  ] user exited with code 42 (rc 0)
 *   [unix  ] threads: all exited, back in kmain
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <hal/mmu.h>
#include <kernel/unix/k_thread.h>

#define DEMO_SGI 0u

/* Lesson 4: the user program's page table and where it is linked. */
extern char __user_text[];
extern char __user_stack_top[];
extern void user_main(uint32_t arg);

static uint32_t s_user_table[HAL_MMU_L1_ENTRIES] __attribute__((aligned(HAL_MMU_L1_ALIGN)));

#define USER_TEXT_VA ((uintptr_t)__user_text)
#define USER_STACK_TOP ((uintptr_t)__user_stack_top)
#define USER_TEXT_PA 0x40100000u
#define USER_STACK_PA 0x40200000u
#define USER_SECTION 0x100000u

#define SYS_WRITE 1u
#define SYS_REPORT 2u

static volatile uint32_t s_ticks;
static volatile uint32_t s_sgis;

/* The kernel's tick: every later milestone (timer queues, pre-emption)
 * hangs off this counter. */
void hal_tick_isr(void)
{
    s_ticks++;
}

static void sgi_isr(void)
{
    s_sgis++;
}

/* Lesson 4: the kernel's side of the system calls. The addresses in are
 * user addresses, valid only while the program runs (its table is the one
 * the CPU uses for the low half). SYS_WRITE copies the bytes into a
 * kernel buffer before printing, bounded to the size given: the kernel
 * never trusts a user pointer or a user length. */
#define SYS_WRITE_MAX 256

uint32_t hal_user_syscall_handler(uint32_t nr, uint32_t a0, uint32_t a1, uint32_t a2)
{
    (void)a2;
    switch (nr) {
    case SYS_WRITE: {
        static char buf[SYS_WRITE_MAX];
        uint32_t n = a1 < SYS_WRITE_MAX - 1u ? a1 : SYS_WRITE_MAX - 1u;
        const char *src = (const char *)a0;
        for (uint32_t i = 0; i < n; i++) {
            buf[i] = src[i];
        }
        buf[n] = '\0';
        k_printf("[unix  ] user says: %s", buf);
        return n;
    }
    case SYS_REPORT:
        k_printf("[unix  ] user reports %" PRIu32 "\n", a0);
        return 0u;
    default:
        k_printf("[unix  ] user asked for unknown syscall %" PRIu32 "\n", nr);
        return (uint32_t)-1;
    }
}

/* Maps the program where it is linked, installs the table and runs the
 * program; returns what hal_user_enter returned. */
static int run_user(uint32_t arg, uint32_t *exit_code)
{
    for (unsigned i = 0; i < HAL_MMU_L1_ENTRIES; i++) {
        s_user_table[i] = 0u;
    }
    hal_mmu_user_map(s_user_table, USER_TEXT_VA, USER_TEXT_PA, USER_SECTION);
    hal_mmu_user_map(s_user_table, USER_STACK_TOP - USER_SECTION, USER_STACK_PA, USER_SECTION);
    hal_mmu_user_switch(s_user_table);
    k_printf("[unix  ] user at %#" PRIx32 " (physical %#" PRIx32 "), stack top %#" PRIx32 "\n",
             (uint32_t)USER_TEXT_VA, (uint32_t)USER_TEXT_PA, (uint32_t)USER_STACK_TOP);
    return hal_user_enter(USER_TEXT_VA, USER_STACK_TOP, arg, exit_code);
}

/* Runs the user program twice from a thread of its own, exactly as
 * kmain did in milestone 4: with argument 0 the program reads the
 * kernel and is stopped, with argument 1 it exits. From the kernel's
 * side a user program is a call that returns; the thread goes on. */
static void thread_user(void *arg)
{
    (void)arg;
    uint32_t exit_code = 0;
    k_printf("[unix  ] user arg 0: the program reads the kernel\n");
    run_user(0, &exit_code);
    k_printf("[unix  ] user stopped by the kernel, back at tick %" PRIu32 "\n", s_ticks);
    k_printf("[unix  ] user arg 1: the program exits\n");
    int rc = run_user(1, &exit_code);
    k_printf("[unix  ] user exited with code %" PRIu32 " (rc %d)\n", exit_code, rc);
    k_thread_exit();
}

/* Lesson 5: cooperative kernel threads. Each thread prints its name and a
 * round number, then yields; the order of the lines is the round-robin
 * order of creation, because nothing pre-empts a thread. A thread ends
 * with k_thread_exit(); returning from the function would be a panic. */
#define THREAD_ROUNDS 3
#define THREAD_STACK_WORDS 512

static uint32_t s_stack_a[THREAD_STACK_WORDS] __attribute__((aligned(8)));
static uint32_t s_stack_b[THREAD_STACK_WORDS] __attribute__((aligned(8)));
static uint32_t s_stack_c[THREAD_STACK_WORDS] __attribute__((aligned(8)));
static uint32_t s_stack_user[THREAD_STACK_WORDS] __attribute__((aligned(8)));

static void thread_talker(void *arg)
{
    const char *name = (const char *)arg;
    for (uint32_t round = 1; round <= THREAD_ROUNDS; round++) {
        k_printf("[unix  ] thread %s: round %" PRIu32 " (%s)\n", name, round,
                 k_thread_name(k_thread_self()));
        k_thread_yield();
    }
    k_printf("[unix  ] thread %s: done\n", name);
    k_thread_exit();
}

static void lesson_threads(void)
{
    k_thread_create("ping", thread_talker, "ping", s_stack_a, sizeof(s_stack_a));
    k_thread_create("pong", thread_talker, "pong", s_stack_b, sizeof(s_stack_b));
    k_thread_create("zoom", thread_talker, "zoom", s_stack_c, sizeof(s_stack_c));
    k_thread_create("user", thread_user, NULL, s_stack_user, sizeof(s_stack_user));
    k_printf("[unix  ] threads: %u created, starting\n", k_thread_count());
    k_thread_start();
    k_printf("[unix  ] threads: all exited, back in kmain\n");
}

void kmain(void)
{
    hal_irq_disable();
    hal_board_init();
    k_printf("\n=== anvil / unix profile ===\n");
    hal_boot_info();
    k_printf("tick   : %" PRIu32 " Hz from the generic timer, sgi %u for the demo\n",
             hal_tick_hz(), DEMO_SGI);

    hal_irq_init();
    hal_irq_attach(DEMO_SGI, sgi_isr);
    hal_irq_enable();

    uint32_t reported = 0;
    bool pended = false;
    bool handled = false;
    for (;;) {
        hal_wait_for_interrupt();
        /* Every report is written from thread mode, never from a handler. */
        if (s_ticks >= 10u && reported == 0u) {
            reported = 10u;
            k_printf("[unix  ] 10 ticks = 1 s\n");
        }
        if (s_ticks >= 20u && !pended) {
            pended = true;
            k_printf("[unix  ] SGI %u pended from thread mode\n", DEMO_SGI);
            hal_irq_pend(DEMO_SGI);
        }
        if (s_sgis != 0u && !handled) {
            handled = true;
            k_printf("[unix  ] SGI %u handled\n", DEMO_SGI);
        }
        if (s_ticks >= 30u) {
            k_printf("[unix  ] uptime %" PRIu32 " s\n", s_ticks / hal_tick_hz());
            k_printf("[unix  ] mmu on: %u sections\n", hal_mmu_sections());
            lesson_threads();
            for (;;) {
                hal_wait_for_interrupt();
            }
        }
    }
}
