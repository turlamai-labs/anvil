/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Unix profile entry. Milestone M2 gave the Cortex-A port its interrupt
 * path, M3 turned the MMU on (the kernel has run at its high-half address
 * since the bootstrap in hal/arm-a/startup.S), M4 ran a program in user
 * mode, M5 added kernel threads (unix/kernel/k_thread.c), M6 made the
 * program a process (unix/kernel/k_proc.c): an ELF file loaded into an
 * address space of its own, with fork, wait and exit as system calls,
 * and M7 gave the kernel files: a character device model (k_dev.c), a
 * path lookup (k_vfs.c), open files (k_file.c) and a ROM file system
 * (k_romfs.c) that exec loads programs from.
 *
 * The program runs four times, each time as a new process from the
 * same file. With arg 0 it reads the kernel's text; the read faults, the
 * HAL reports the address and stops the process, and the kernel
 * continues, which is the whole point of the two halves. With arg 1 it
 * forks: parent and child take turns (the scheduler, k_proc.c), each
 * yields once, and the parent's wait blocks it until the child exits.
 * With arg 2 it execs itself with arg 3 and ends as that image, writing
 * through the descriptor the previous image left open. With arg 4 it
 * never yields, and the timer's interrupt takes the CPU away from it
 * every two ticks. With arg 5 it lists the directories /bin and /dev
 * (a read on a directory is one name) and reads /bin/etc/motd, a file
 * below a directory.
 *
 * Lines the smoke test asserts (the full list is profile unix in
 * tools/build.rkt):
 *   [unix  ] fs: ... bytes at /bin, console at /dev/console
 *   [unix  ] proc 1 (user_hello): /bin/user_hello, ...
 *   hello from user mode            (written by the program itself)
 *   user fault: data abort: pc=... far=0xc0081000 section permission fault
 *   [unix  ] proc 1 (user_hello): exec ... bytes from /bin/user_hello
 *   hello from the exec'd image
 *   [unix  ] proc 1 (user_hello) preempted at tick ...
 *   dir /bin:                        (written by the program itself)
 *   motd: hello from a file
 *   [unix  ] threads: all exited, back in kmain
 *   [unix  ] idle: N sleeps, T ticks with the tick stopped
 */

#include <inttypes.h>

#include <hal/hal.h>
#include <hal/mmu.h>
#include <unix/kernel/k_blk.h>
#include <unix/kernel/k_cache.h>
#include <unix/kernel/k_errno.h>
#include <unix/kernel/k_console.h>
#include <unix/kernel/k_diskfs.h>
#include <unix/kernel/k_file.h>
#include <unix/kernel/k_pipe.h>
#include <unix/kernel/k_proc.h>
#include <unix/kernel/k_ramfs.h>
#include <unix/kernel/k_romfs.h>
#include <unix/kernel/k_thread.h>
#include <unix/kernel/k_user.h>
#include <unix/kernel/k_vfs.h>
#include <unix/kernel/k_virtio_blk.h>

#define DEMO_SGI 0u

/* The user programs as a file system: tools/build.rkt links each program
 * of unix/examples on its own and packs the ELFs into a ROM image the
 * kernel mounts at /bin. The kernel knows no symbol of a program: it
 * knows /bin/user_hello, as it will know files on a disk. */
extern const uint8_t g_romfs[];
extern const unsigned g_romfs_size;

#define ROMFS_MOUNT "/bin"

/* The file system: the device table at /dev with the console in it, the
 * ROM image at /bin, and the RAM file system at /tmp, the writable one. */
static void mount_fs(void)
{
    k_console_init();
    k_vfs_mount_dev();
    if (!k_romfs_mount(g_romfs, (uint32_t)g_romfs_size)) {
        hal_panic("kmain: the ROM image is not a ROM image");
    }
    k_ramfs_mount();
    k_printf("[unix  ] fs: %u bytes at %s, console at /dev/console, ram at /tmp\n",
             g_romfs_size, ROMFS_MOUNT);
    /* The disk: the first virtio-blk device, as /dev/vblk. A board without
     * one has no disk, and nothing else here needs it. */
    uint32_t sectors = k_virtio_blk_init();
    if (sectors != 0u) {
        k_printf("[unix  ] blk: virtio-blk at /dev/vblk, %u sectors of %u bytes (%u KiB)\n",
                 (unsigned)sectors, (unsigned)K_BLK_SECTOR, (unsigned)(sectors * K_BLK_SECTOR / 1024u));
    } else {
        k_printf("[unix  ] blk: no virtio-blk device\n");
    }
    /* The file system on that disk: /disk, the one tree whose files are
     * still there after the board is reset. The image the build tool made
     * has the Bellows file system; a disk with something else on it, or
     * none, leaves /disk unmounted and the rest of the kernel unaffected. */
    uint32_t blocks = 0u;
    uint32_t inodes = 0u;
    if (sectors != 0u && k_diskfs_mount("vblk", &blocks, &inodes)) {
        k_printf("[unix  ] disk: bellows fs at /disk, %u blocks, %u inodes\n",
                 (unsigned)blocks, (unsigned)inodes);
    } else {
        k_printf("[unix  ] disk: no bellows fs on /dev/vblk\n");
    }
}

static volatile uint32_t s_ticks;
static volatile uint32_t s_sgis;

/* The kernel's tick: every later milestone (timer queues, pre-emption)
 * hangs off this counter. */
void hal_tick_isr(void)
{
    s_ticks++;
    k_proc_tick();
}

static void sgi_isr(void)
{
    s_sgis++;
}

/* The kernel's side of the system calls. The addresses in are user
 * addresses, valid only while the program runs (its table is the one
 * the CPU uses for the low half); every byte that crosses is copied
 * through a kernel buffer bounded by the kernel (k_user.h), never
 * trusted. fork, wait and getpid belong to the process table; open,
 * read, write, lseek and close to the file table, with the program's bytes
 * copied in and out around them. SYS_REPORT is the lesson's own: a
 * number on the console, so that a program can show what it holds. */
#define SYS_REPORT 2u
#define K_USER_BUF_MAX 128u

static uint32_t sys_read_write(uint32_t fd, uint32_t buf, uint32_t n, bool write)
{
    static uint8_t copy[K_USER_BUF_MAX];
    if (n > K_USER_BUF_MAX) {
        n = K_USER_BUF_MAX;
    }
    uint32_t pid = k_proc_current();
    if (write) {
        k_user_in(copy, buf, n);
        return (uint32_t)k_file_write(pid, (int)fd, copy, n);
    }
    int got = k_file_read(pid, (int)fd, copy, n);
    if (got > 0) {
        k_user_out(buf, copy, (uint32_t)got);
    }
    return (uint32_t)got;
}

/* The file, memory and process calls this file answers (the kernel's
 * own are k_proc_syscall's, tried first). */
static uint32_t file_syscall(uint32_t nr, uint32_t a0, uint32_t a1, uint32_t a2)
{
    switch (nr) {
    case K_SYS_OPEN: {
        static char path[32];
        if (!k_user_str(path, a0, sizeof(path))) {
            k_errno_set(EFAULT);
            return (uint32_t)K_FD_NONE;
        }
        return (uint32_t)k_file_open(k_proc_current(), path, a1);
    }
    case K_SYS_READ:
        return sys_read_write(a0, a1, a2, false);
    case K_SYS_WRITE:
        return sys_read_write(a0, a1, a2, true);
    case K_SYS_CLOSE:
        return (uint32_t)k_file_close(k_proc_current(), (int)a0);
    case K_SYS_LSEEK: {
        uint32_t pos = 0u;
        if (k_file_lseek(k_proc_current(), (int)a0, (int32_t)a1, a2, &pos) != 0) {
            return (uint32_t)-1;
        }
        return pos;
    }
    case K_SYS_DUP:
        return (uint32_t)k_file_dup(k_proc_current(), (int)a0);
    case K_SYS_FTRUNCATE:
        return (uint32_t)k_file_truncate(k_proc_current(), (int)a0, a1);
    case K_SYS_TRUNCATE: {
        static char path[32];
        if (!k_user_str(path, a0, sizeof(path))) {
            k_errno_set(EFAULT);
            return (uint32_t)-1;
        }
        return (uint32_t)k_file_truncate_path(path, k_proc_cwd(k_proc_current()), a1);
    }
    case K_SYS_FSYNC:
        return (uint32_t)k_file_sync(k_proc_current(), (int)a0);
    case K_SYS_DUP2:
        return (uint32_t)k_file_dup2(k_proc_current(), (int)a0, (int)a1);
    case K_SYS_SBRK:
        return (uint32_t)k_proc_sbrk((int32_t)a0);
    case K_SYS_SELECT: {
        /* The two sets come in as single words (a 0 address: none), and
         * go back as the descriptors that are ready. a0 holds nfds in
         * its low 8 bits and a time limit in kernel ticks above them (0:
         * no limit). */
        uint32_t readfds = 0u, writefds = 0u;
        if (a1 != 0u) {
            k_user_in((uint8_t *)&readfds, a1, sizeof(readfds));
        }
        if (a2 != 0u) {
            k_user_in((uint8_t *)&writefds, a2, sizeof(writefds));
        }
        int ready = k_file_select(k_proc_current(), a0 & 0xffu, &readfds, &writefds, a0 >> 8);
        if (ready >= 0) {
            if (a1 != 0u) {
                k_user_out(a1, (const uint8_t *)&readfds, sizeof(readfds));
            }
            if (a2 != 0u) {
                k_user_out(a2, (const uint8_t *)&writefds, sizeof(writefds));
            }
        }
        return (uint32_t)ready;
    }
    case K_SYS_PIPE: {
        /* The two ends, as two descriptors in a0 (an int[2] in the
         * program), made from vnodes the kernel holds (k_pipe.c). */
        k_vnode rd, wr;
        if (!k_pipe_create(&rd, &wr)) {
            return (uint32_t)-1;
        }
        int r = k_file_open_vnode(k_proc_current(), &rd, K_OPEN_RDONLY);
        int w = k_file_open_vnode(k_proc_current(), &wr, K_OPEN_WRONLY);
        if (r == K_FD_NONE || w == K_FD_NONE) {
            if (r != K_FD_NONE) {
                k_file_close(k_proc_current(), r);
            }
            if (w != K_FD_NONE) {
                k_file_close(k_proc_current(), w);
            }
            return (uint32_t)-1;
        }
        int32_t fds[2] = {r, w};
        k_user_out(a0, (const uint8_t *)fds, sizeof(fds));
        return 0u;
    }
    case K_SYS_EXEC: {
        static char exec_path[32];
        if (!k_user_str(exec_path, a0, sizeof(exec_path))) {
            return (uint32_t)-1;
        }
        /* Returns only on failure: success continues as the new program. */
        return (uint32_t)k_proc_exec(exec_path, a1);
    }
    case K_SYS_EXECVE: {
        static char execve_path[32];
        if (!k_user_str(execve_path, a0, sizeof(execve_path))) {
            return (uint32_t)-1;
        }
        /* The same: the arguments (a1) are the new program's argv, the
         * environment (a2) its environ. */
        return (uint32_t)k_proc_execve(execve_path, a1, a2);
    }
    case SYS_REPORT:
        k_printf("[unix  ] user reports %" PRIu32 "\n", a0);
        return 0u;
    default:
        k_printf("[unix  ] user asked for unknown syscall %" PRIu32 "\n", nr);
        k_errno_set(ENOSYS);
        return (uint32_t)-1;
    }
}

uint32_t hal_user_syscall_handler(uint32_t nr, uint32_t a0, uint32_t a1, uint32_t a2)
{
    uint32_t result;
    if (k_proc_syscall(nr, a0, a1, a2, &result)) {
        return result;   /* its own calls write the thread's errno there */
    }
    result = file_syscall(nr, a0, a1, a2);
    k_proc_call_result((int32_t)result);
    return result;
}

/* Lesson 6 and 7: processes from files. The same file three times: a fault
 * stops the first process and the kernel goes on; the second forks; the
 * third execs itself with another argument and ends as the new image. */
#define PROGRAM "/bin/user_hello"

static void lesson_processes(void)
{
    uint32_t code = 0;
    bool faulted = false;
    k_pid faulty = k_proc_spawn(PROGRAM, 0u);
    k_proc_run(faulty, &code, &faulted);
    k_proc_reap(faulty);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone%s, back at tick %" PRIu32 "\n",
             (uint32_t)faulty, faulted ? " (fault)" : "", s_ticks);

    k_pid parent = k_proc_spawn(PROGRAM, 1u);
    k_proc_run(parent, &code, &faulted);
    k_proc_reap(parent);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)parent,
             code);

    k_pid execed = k_proc_spawn(PROGRAM, 2u);
    k_proc_run(execed, &code, &faulted);
    k_proc_reap(execed);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)execed,
             code);

    /* One that never yields: the timer takes the CPU away from it. */
    k_pid spinner = k_proc_spawn(PROGRAM, 4u);
    k_proc_run(spinner, &code, &faulted);
    k_proc_reap(spinner);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)spinner,
             code);

    /* One that lists the directories and reads a file below one. */
    k_pid listed = k_proc_spawn(PROGRAM, 5u);
    k_proc_run(listed, &code, &faulted);
    k_proc_reap(listed);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)listed,
             code);

    /* One that writes a file in /tmp, reads it back, and is refused on
     * /bin: the RAM file system is writable, the ROM image is not. */
    k_pid writer = k_proc_spawn(PROGRAM, 6u);
    k_proc_run(writer, &code, &faulted);
    k_proc_reap(writer);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)writer,
             code);

    /* One that uses the POSIX layer: dup, a pipe, anonymous memory, a
     * thread in the same address space, and sleep (unix/examples, arg 7). */
    k_pid posix = k_proc_spawn(PROGRAM, 7u);
    k_proc_run(posix, &code, &faulted);
    k_proc_reap(posix);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)posix,
             code);

    /* One whose pipe makes two processes wait for each other: the
     * parent's read blocks until the child writes, then sees the end of
     * the file (unix/examples, arg 8). */
    k_pid piped = k_proc_spawn(PROGRAM, 8u);
    k_proc_run(piped, &code, &faulted);
    k_proc_reap(piped);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)piped,
             code);

    /* One that runs a shell from a pipe: exec with arguments, dup2 onto
     * descriptor 0, wait for any child (unix/examples, arg 9). */
    k_pid shelled = k_proc_spawn(PROGRAM, 9u);
    k_proc_run(shelled, &code, &faulted);
    k_proc_reap(shelled);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)shelled,
             code);

    /* One that takes a heap with sbrk and waits on two pipes with
     * select (unix/examples, arg 10). */
    k_pid heap = k_proc_spawn(PROGRAM, 10u);
    k_proc_run(heap, &code, &faulted);
    k_proc_reap(heap);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)heap,
             code);

    /* One that runs signal handlers over its own code and is then ended
     * by a signal it does not catch (unix/examples, arg 11). */
    k_pid signalled = k_proc_spawn(PROGRAM, 11u);
    k_proc_run(signalled, &code, &faulted);
    k_proc_reap(signalled);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)signalled,
             code);
    /* Directories, the working directory and removal (unix/examples, arg 12). */
    k_pid dirs = k_proc_spawn(PROGRAM, 12u);
    k_proc_run(dirs, &code, &faulted);
    k_proc_reap(dirs);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)dirs, code);
    /* The shell with a pipeline, redirection, cd and a background job
     * (unix/examples, arg 13). */
    k_pid shelled2 = k_proc_spawn(PROGRAM, 13u);
    k_proc_run(shelled2, &code, &faulted);
    k_proc_reap(shelled2);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)shelled2, code);
    /* stat, a directory listing, the heap and ls (unix/examples, arg 14). */
    k_pid stat_ed = k_proc_spawn(PROGRAM, 14u);
    k_proc_run(stat_ed, &code, &faulted);
    k_proc_reap(stat_ed);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)stat_ed, code);
    k_pid disk_ed = k_proc_spawn(PROGRAM, 15u);
    k_proc_run(disk_ed, &code, &faulted);
    k_proc_reap(disk_ed);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)disk_ed, code);
    k_pid fs_ed = k_proc_spawn(PROGRAM, 16u);
    k_proc_run(fs_ed, &code, &faulted);
    k_proc_reap(fs_ed);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)fs_ed, code);
    /* Lesson 17: the program copies /bin/echo to the disk and execs the
     * copy, so what exits is echo with its own name. */
    k_pid on_disk = k_proc_spawn(PROGRAM, 17u);
    k_proc_run(on_disk, &code, &faulted);
    k_proc_reap(on_disk);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)on_disk, code);
    k_pid with_env = k_proc_spawn(PROGRAM, 18u);
    k_proc_run(with_env, &code, &faulted);
    k_proc_reap(with_env);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)with_env, code);
    k_pid renamed = k_proc_spawn(PROGRAM, 19u);
    k_proc_run(renamed, &code, &faulted);
    k_proc_reap(renamed);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)renamed, code);
    /* Lesson 20: a file mapped into memory, shared and private
     * (unix/examples, arg 20). */
    k_pid mapped = k_proc_spawn(PROGRAM, 20u);
    k_proc_run(mapped, &code, &faulted);
    k_proc_reap(mapped);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)mapped, code);
    /* Lesson 21: a mutex and a condition variable over the futex
     * (unix/examples, arg 21). */
    k_pid locked = k_proc_spawn(PROGRAM, 21u);
    k_proc_run(locked, &code, &faulted);
    k_proc_reap(locked);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)locked, code);
    /* Lesson 22: the page cache (unix/examples, arg 22). */
    k_pid cached = k_proc_spawn(PROGRAM, 22u);
    k_proc_run(cached, &code, &faulted);
    k_proc_reap(cached);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)cached, code);
    /* Lesson 23: errno (unix/examples, arg 23). */
    k_pid errored = k_proc_spawn(PROGRAM, 23u);
    k_proc_run(errored, &code, &faulted);
    k_proc_reap(errored);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)errored, code);
    /* Lesson 24: a file's size (unix/examples, arg 24). */
    k_pid sized = k_proc_spawn(PROGRAM, 24u);
    k_proc_run(sized, &code, &faulted);
    k_proc_reap(sized);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)sized, code);
    /* Lesson 25: a time limit on waiting (unix/examples, arg 25). */
    k_pid limited = k_proc_spawn(PROGRAM, 25u);
    k_proc_run(limited, &code, &faulted);
    k_proc_reap(limited);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)limited, code);
    /* Lesson 26: a detached thread (unix/examples, arg 26). */
    k_pid detached = k_proc_spawn(PROGRAM, 26u);
    k_proc_run(detached, &code, &faulted);
    k_proc_reap(detached);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)detached, code);
    /* Lesson 27: the shell appends, fits names and sets a name (unix/examples, arg 27). */
    k_pid globbed = k_proc_spawn(PROGRAM, 27u);
    k_proc_run(globbed, &code, &faulted);
    k_proc_reap(globbed);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)globbed, code);
    k_pid linked = k_proc_spawn(PROGRAM, 28u);
    k_proc_run(linked, &code, &faulted);
    k_proc_reap(linked);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)linked, code);
    k_pid clocked = k_proc_spawn(PROGRAM, 29u);
    k_proc_run(clocked, &code, &faulted);
    k_proc_reap(clocked);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)clocked, code);
    k_pid mounted = k_proc_spawn(PROGRAM, 30u);
    k_proc_run(mounted, &code, &faulted);
    k_proc_reap(mounted);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)mounted, code);
    k_pid tooled = k_proc_spawn(PROGRAM, 31u);
    k_proc_run(tooled, &code, &faulted);
    k_proc_reap(tooled);
    k_printf("[unix  ] kmain: process %" PRIu32 " gone with code %" PRIu32 "\n", (uint32_t)tooled, code);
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
    uint32_t stops = 0;
    uint32_t slept = 0;
    k_proc_idle_stats(&stops, &slept);
    k_printf("[unix  ] idle: %" PRIu32 " sleeps, %" PRIu32 " ticks with the tick stopped\n",
             stops, slept);
    uint32_t filled = 0;
    uint32_t hits = 0;
    uint32_t pushed = 0;
    k_cache_stats(&filled, &hits, &pushed);
    k_printf("[unix  ] cache: %" PRIu32 " pages read in, %" PRIu32 " found, %" PRIu32 " pushed out\n",
             filled, hits, pushed);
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
    mount_fs();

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
