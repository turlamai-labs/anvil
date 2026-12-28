/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Unix profile entry. Milestone M2 gave the Cortex-A port its interrupt
 * path, M3 turned the MMU on (the kernel has run at its high-half address
 * since the bootstrap in hal/arm-a/startup.S), M4 ran a program in user
 * mode, M5 added kernel threads (kernel/unix/k_thread.c), and M6 made
 * the program a process (kernel/unix/k_proc.c): an ELF file loaded into an
 * address space of its own, with fork, wait and exit as system calls.
 *
 * The program runs twice, each time as a new process from the same file.
 * With arg 0 it reads the kernel's text; the read faults, the HAL
 * reports the address and stops the process, and the kernel continues,
 * which is the whole point of the two halves. With arg 1 it forks: the
 * child runs first (cooperative), the parent waits for its code.
 *
 * Lines the smoke test asserts:
 *   [unix  ] 10 ticks = 1 s
 *   [unix  ] SGI 0 pended from thread mode
 *   [unix  ] SGI 0 handled
 *   [unix  ] uptime 3 s
 *   [unix  ] mmu on: 130 sections
 *   [unix  ] thread ping: round 1 (ping)
 *   [unix  ] thread zoom: round 3 (zoom)
 *   [unix  ] proc 1 (user_hello): 1 segments, ... bytes, entry 0x100000
 *   [unix  ] user reports 4662
 *   user fault: data abort: pc=... far=0xc0081000 section permission fault
 *   [unix  ] proc 1 (user_hello) stopped by the kernel with code 0
 *   [unix  ] proc 2 (user_hello): 1 segments
 *   [unix  ] proc 2 forked: proc 3
 *   [unix  ] user reports 4761
 *   [unix  ] proc 3 (user_hello) exited with code 7
 *   [unix  ] user reports 4661
 *   [unix  ] proc 3 reaped
 *   [unix  ] proc 2 (user_hello) exited with code 7
 *   [unix  ] threads: all exited, back in kmain
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <hal/mmu.h>
#include <kernel/unix/k_proc.h>
#include <kernel/unix/k_thread.h>

#define DEMO_SGI 0u

/* The user program as a file: tools/build.rkt links
 * examples/unix/user_hello.c on its own and hands the ELF to the kernel
 * as this array. */
extern const uint8_t g_user_hello[];
extern const unsigned g_user_hello_size;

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

/* The kernel's side of the system calls. The addresses in are user
 * addresses, valid only while the program runs (its table is the one
 * the CPU uses for the low half). SYS_WRITE copies the bytes into a
 * kernel buffer before printing, bounded to the size given: the kernel
 * never trusts a user pointer or a user length. fork, wait and getpid
 * belong to the process table and are answered there. */
#define SYS_WRITE_MAX 256

uint32_t hal_user_syscall_handler(uint32_t nr, uint32_t a0, uint32_t a1, uint32_t a2)
{
    (void)a2;
    uint32_t result;
    if (k_proc_syscall(nr, a0, &result)) {
        return result;
    }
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

/* Lesson 6: processes. The same file twice: a fault stops the first
 * process and the kernel goes on; the second forks. */
static void lesson_processes(void)
{
    k_pid faulty = k_proc_spawn("user_hello", g_user_hello, g_user_hello_size, 0u);
    uint32_t code = 0;
    bool faulted = false;
    k_proc_run(faulty, &code, &faulted);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone%s, back at tick %" PRIu32 "\n",
             (uint32_t)faulty, faulted ? " (fault)" : "", s_ticks);

    k_pid parent = k_proc_spawn("user_hello", g_user_hello, g_user_hello_size, 1u);
    k_proc_run(parent, &code, &faulted);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)parent,
             code);
}

/* Lesson 5: cooperative kernel threads. Each thread prints its name and a
 * round number, then yields; the order of the lines is the round-robin
 * order of creation, because nothing pre-empts a thread. A thread ends
 * with k_thread_exit(); returning from the function would be a panic. */
#define THREAD_ROUNDS 3
#define THREAD_STACK_WORDS 512
/* The thread that runs processes also carries the kernel's system call
 * handlers, which run on its stack: more room than the talkers need. */
#define THREAD_STACK_USER_WORDS 2048

static uint32_t s_stack_a[THREAD_STACK_WORDS] __attribute__((aligned(8)));
static uint32_t s_stack_b[THREAD_STACK_WORDS] __attribute__((aligned(8)));
static uint32_t s_stack_c[THREAD_STACK_WORDS] __attribute__((aligned(8)));
static uint32_t s_stack_user[THREAD_STACK_USER_WORDS] __attribute__((aligned(8)));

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

/* The processes run from a thread of their own: the kernel's work is a
 * thread like any other, and the scheduler does not know what it does. */
static void thread_user(void *arg)
{
    (void)arg;
    lesson_processes();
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
