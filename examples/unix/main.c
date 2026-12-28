/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Unix profile entry. Milestone M2 gave the Cortex-A port its interrupt
 * path, M3 turned the MMU on (the kernel has run at its high-half address
 * since the bootstrap in hal/arm-a/startup.S), M4 ran a program in user
 * mode from a copy linked into the kernel image, and M6 loads it as an
 * ELF file instead (kernel/unix/k_elf.c): the program is built apart and
 * carried in the kernel as bytes. The kernel's side of the program's
 * system calls is below.
 *
 * The program runs twice. With arg 0 it reads the kernel's text; the read
 * faults, the HAL reports the address and stops the program, and the
 * kernel continues, which is the whole point of the two halves. With arg
 * 1 it exits through the system call.
 *
 * Milestone 5 added kernel threads (kernel/unix/k_thread.c): the lesson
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
 *   [unix  ] elf: 1 segments, ... bytes, entry 0x100000, arena 0x41200000
 *   [unix  ] user says: hello from user mode
 *   [unix  ] user reports 4662
 *   user fault: data abort: pc=... far=0xc0081000 section permission fault
 *   [unix  ] user exited with code 42 (rc 0)
 *   [unix  ] threads: all exited, back in kmain
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <hal/mmu.h>
#include <kernel/unix/k_elf.h>
#include <kernel/unix/k_thread.h>
#include <lib/string.h>

#define DEMO_SGI 0u

/* Milestone 6: the program is an ELF file, not part of the kernel image.
 * The build tool links examples/unix/user_hello.c with
 * boards/virt/user.ld and hands the bytes to the kernel as this array;
 * kernel/unix/k_elf.c reads the headers and the kernel maps and copies
 * the segments (load_user below).
 */
extern const uint8_t g_user_hello[];
extern const unsigned g_user_hello_size;

static uint32_t s_user_table[HAL_MMU_L1_ENTRIES] __attribute__((aligned(HAL_MMU_L1_ALIGN)));

/* Where the kernel puts a program in RAM: 1 MB sections handed out in
 * order from this address (a real allocator comes with fork). The
 * program's stack is the first section of the arena. */
#define USER_ARENA_PA 0x41000000u
#define USER_ARENA_END 0x42000000u
#define USER_STACK_VA 0x00200000u
#define USER_SECTION 0x100000u

/* One program's placement, rebuilt for every run: the next free 1 MB
 * section of the arena. */
static uint32_t s_arena_next;

/* Maps the sections a segment covers and copies it in. The kernel writes
 * through its own mapping of the same physical pages (address | bit 31),
 * the program reads them through its table at `va`. */
static bool user_segment(void *ctx, uint32_t va, const uint8_t *src, uint32_t filesz,
                         uint32_t memsz)
{
    (void)ctx;
    if (va >= 0x80000000u) {
        k_printf("[unix  ] elf: segment at %#" PRIx32 " is not a user address\n", va);
        return false;
    }
    uint32_t first = va & ~(USER_SECTION - 1u);
    uint32_t last = (va + memsz - 1u) & ~(USER_SECTION - 1u);
    for (uint32_t sec = first; sec <= last; sec += USER_SECTION) {
        if (s_arena_next + USER_SECTION > USER_ARENA_END) {
            k_printf("[unix  ] elf: out of arena\n");
            return false;
        }
        uint32_t pa = s_arena_next;
        hal_mmu_user_map(s_user_table, sec, pa, USER_SECTION);
        s_arena_next += USER_SECTION;

        /* The part of the segment inside this section: from the segment
         * (or the section start) to the section end (or the segment end). */
        uint32_t start = sec < va ? va : sec;
        uint32_t end = va + memsz;
        if (end > sec + USER_SECTION) {
            end = sec + USER_SECTION;
        }
        uint8_t *dst = (uint8_t *)((pa + (start - sec)) | 0x80000000u);
        uint32_t n = end - start;
        uint32_t in_file = (va + filesz > start) ? (va + filesz - start) : 0u;
        if (in_file > n) {
            in_file = n;
        }
        memcpy(dst, src + (start - va), in_file);
        memset(dst + in_file, 0, n - in_file);
    }
    return true;
}

/* Loads the ELF, maps its stack, installs the table and runs the
 * program; returns what hal_user_enter returned, -2 if the file is not
 * loadable. */
static int run_user(uint32_t arg, uint32_t *exit_code)
{
    for (unsigned i = 0; i < HAL_MMU_L1_ENTRIES; i++) {
        s_user_table[i] = 0u;
    }
    s_arena_next = USER_ARENA_PA;
    hal_mmu_user_map(s_user_table, USER_STACK_VA, s_arena_next, USER_SECTION);
    s_arena_next += USER_SECTION;

    k_elf_info info;
    if (!k_elf_load(g_user_hello, g_user_hello_size, user_segment, NULL, &info)) {
        return -2;
    }
    hal_mmu_user_switch(s_user_table);
    k_printf("[unix  ] elf: %u segments, %" PRIu32 " bytes, entry %#" PRIx32 ", arena %#" PRIx32
             "\n",
             info.segments, info.bytes, info.entry, s_arena_next);
    return hal_user_enter(info.entry, USER_STACK_VA + USER_SECTION, arg, exit_code);
}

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

/* Maps the program's sections, loads the ELF and runs the program; returns
 * what hal_user_enter returned. */
static int run_user(uint32_t arg, uint32_t *exit_code);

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
