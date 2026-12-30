/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * The user program of the unix profile. The build tool links it as an
 * ELF of its own (unix/boards/virt/user.ld) and hands the bytes to the kernel,
 * which loads it (unix/kernel/k_elf.c) into a process (k_proc.c). Nothing
 * of the program is inside the kernel image; the kernel knows only its
 * file, its exit code and the fact that it forked.
 *
 * The program does what a Unix program does: it opens a file, writes to
 * it, forks, waits and exits, and with arg 2 it execs itself to become
 * the image with arg 3. Its output goes through "/dev/console", a
 * character device the kernel registered (k_console.c), found by the
 * path (k_vfs.c) and held open as a descriptor (k_file.c): there is no
 * "print" system call, only write. The program itself is a file,
 * /bin/user_hello in the ROM file system (k_romfs.c). The trap under
 * all of it is hal_user_syscall (hal/user.h), the one instruction of
 * the kernel's ABI that lives in user code.
 *
 * With arg == 0 it also tries to read the kernel, which is what the
 * lesson is about: the read faults, and the kernel gets a precise report
 * with the address instead of a corrupted kernel. With arg == 1 it
 * forks: the child inherits the open console and its own copy of the
 * data; both write, both yield, and the kernel's lines show whose turn
 * it is. The child exits with 7; the parent waits for that code (which
 * blocks it, since the child still runs when it asks) and exits with it.
 * never calls yield: it asks for the tick count and spins for ten ticks,
 * and only the kernel's preemption gives anything else a turn. With
 * arg == 5 it lists the directories "/bin" and "/dev" (one name per
 * read) and reads "/bin/etc/motd", a file below a directory.
 */

#include <stddef.h>
#include <stdint.h>

#include <hal/user.h>
#include <unix/kernel/k_file.h>
#include <unix/kernel/k_proc.h>

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <dirent.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <stdio.h>
#include <sys/mount.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define SYS_REPORT 2u
#define BAD_FD (-1)

static const char g_greeting[] = "hello from user mode\n";
static const char g_child[] = "hello from the child\n";
static const char g_parent[] = "hello again from the parent\n";
static const char g_parent_first[] = "hello from the parent\n";
static const char g_child_again[] = "hello from the child again\n";
static const char g_parent_again[] = "hello from the parent again\n";
static const char g_execed[] = "hello from the exec'd image\n";
static const char g_console[] = "/dev/console";
static const char g_missing[] = "/dev/nothing";
static const char g_self[] = "/bin/user_hello";
static const char g_ram_text[] = "written to /tmp\n";
static const char g_posix_intro[] = "posix: dup, pipe, mmap, pthread\n";
static const char g_pipe_text[] = "ping";
static const char g_sig_alrm[] = "[signal] SIGALRM handler ran over the loop\n";
static const char g_sig_usr1[] = "[signal] SIGUSR1 handler ran as raise returned\n";
static const char g_sig_none[] = "[signal] no handler ran\n";
static const char g_dirs[] = "[dirs] made, entered, cleaned and removed\n";
static const char g_shell[] = "[shell] cd, a file, a pipeline and a background job\n";
static const char g_stat[] = "[stat] a file, a directory, a device, a listing, a heap\n";
static const char g_disk[] = "[disk] a block device: seek, a partial sector, two descriptors\n";
static const char g_diskfs[] = "[diskfs] a file system on the disk: files that outlive the board\n";

/* The first place `needle` (without its terminator) is in the `n` bytes
 * of `hay`, or NULL. */
static const char *find_in(const char *hay, int n, const char *needle)
{
    unsigned len = 0u;
    while (needle[len] != '\0') {
        len++;
    }
    if (len == 0u || (int)len > n) {
        return NULL;
    }
    for (int i = 0; i + (int)len <= n; i++) {
        unsigned j = 0u;
        while (j < len && hay[i + j] == needle[j]) {
            j++;
        }
        if (j == len) {
            return hay + i;
        }
    }
    return NULL;
}
static uint32_t g_thread_hits;   /* arg 7: the threads write it, the parent reads it */
static volatile int g_alrm_hits; /* arg 11: what the SIGALRM handler counted */
static volatile int g_usr1_hits;  /* arg 11: what the SIGUSR1 handler counted */

/* A handler is a plain function of the signal's number. It runs over the
 * code the signal interrupted, on the program's own stack, with every
 * other signal blocked; when it returns, that code goes on. */
static void on_signal(int sig)
{
    if (sig == SIGALRM) {
        g_alrm_hits++;
    } else {
        g_usr1_hits++;
    }
}

/* A thread's function: runs in the creator's address space, so it
 * writes the creator's variables. The stack it runs on is the kernel's
 * mapping for the thread; its address is one thing two threads never
 * share. */
static void *thread_body(void *arg)
{
    (void)arg;
    g_thread_hits = g_thread_hits + 1u;
    return NULL;
}

/* Lesson 21's threads: two add to one counter with a yield between the
 * read and the write, so a lost update shows without the mutex and
 * cannot with it; a consumer waits on a condition for a producer. */
static volatile uint32_t g_count;
static volatile uint32_t g_ready;
static volatile uint32_t g_data;
static pthread_mutex_t g_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;

static void *thread_add(void *arg)
{
    for (unsigned i = 0u; i < 50u; i++) {
        if (arg != NULL) {
            (void)pthread_mutex_lock(&g_mutex);
        }
        uint32_t v = g_count;
        (void)sched_yield();
        g_count = v + 1u;
        if (arg != NULL) {
            (void)pthread_mutex_unlock(&g_mutex);
        }
    }
    return NULL;
}

static void *thread_consumer(void *arg)
{
    (void)arg;
    (void)pthread_mutex_lock(&g_mutex);
    while (g_ready == 0u) {
        (void)pthread_cond_wait(&g_cond, &g_mutex);
    }
    g_data = g_data + 1u;
    g_ready = 0u;
    (void)pthread_mutex_unlock(&g_mutex);
    return NULL;
}

/* Lesson 23: fails on purpose and leaves the reason in g_count: the
 * thread's own errno, which the thread that joined it then compares
 * with its own. */
static void *thread_errno(void *arg)
{
    (void)arg;
    if (open("/no/such/in/a/thread", O_RDONLY) == -1) {
        g_count = (uint32_t)errno;
    }
    return NULL;
}

/* Lesson 26: a detached thread leaves a mark and ends without anyone
 * collecting it; one that detaches itself reports what the call said. */
static volatile uint32_t g_mark26;
static volatile int g_self_detach_rc = -100;
static void *thread_mark(void *arg)
{
    (void)arg;
    g_mark26 = 1u;
    return NULL;
}
static void *thread_self_detach(void *arg)
{
    (void)arg;
    g_self_detach_rc = pthread_detach(pthread_self());
    return NULL;
}

static uint32_t g_own = 0x1234u;          /* .data: in the file */
static uint32_t g_zero;                   /* .bss: the kernel zeroes it */

static uint32_t str_len(const char *s)
{
    uint32_t n = 0u;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

/* The program's libc: the kernel's calls with C types around them. */
static int open_file(const char *path)
{
    return (int)hal_user_syscall(K_SYS_OPEN, (uint32_t)path, K_OPEN_RDWR, 0u);
}

/* open with O_CREAT: the file is made when it is not there. */
static int open_create(const char *path)
{
    return (int)hal_user_syscall(K_SYS_OPEN, (uint32_t)path, K_OPEN_RDWR | K_OPEN_CREAT, 0u);
}

static uint32_t write_file(int fd, const char *s)
{
    return hal_user_syscall(K_SYS_WRITE, (uint32_t)fd, (uint32_t)s, str_len(s));
}

static uint32_t close_file(int fd)
{
    return hal_user_syscall(K_SYS_CLOSE, (uint32_t)fd, 0u, 0u);
}

static int exec_file(const char *path, uint32_t arg)
{
    return (int)hal_user_syscall(K_SYS_EXEC, (uint32_t)path, arg, 0u);
}

static int read_file(int fd, char *buf, uint32_t n)
{
    return (int)hal_user_syscall(K_SYS_READ, (uint32_t)fd, (uint32_t)buf, n);
}

/* Lists a directory: each read returns one name, 0 ends the list. */
static void list_dir(int con, const char *title, const char *path)
{
    static char buf[64];
    write_file(con, title);
    int dir = open_file(path);
    int n;
    while ((n = read_file(dir, buf, sizeof buf)) > 0) {
        write_file(con, "  ");
        write_file(con, buf);
        write_file(con, "\n");
    }
    close_file(dir);
}

/* Whether the first n bytes of two texts are the same (no string.h in a
 * program: five bytes are compared a byte at a time). */
static char pattern(uint32_t at)
{
    return (char)('a' + (at % 26u));   /* the letter at a byte of a made file */
}

static int same(const char *a, const char *b, unsigned n)
{
    for (unsigned i = 0u; i < n; i++) {
        if (a[i] != b[i]) {
            return 0;
        }
    }
    return 1;
}

/* Entry: r0 = arg, from the kernel: spawn's argument, or exec's. */
__attribute__((noreturn)) void user_main(uint32_t arg)
{
    /* arg 3 is the image exec'd below: the same file, a new program. Its
     * descriptor 0 is the console the previous image opened: exec keeps
     * open files, so the new program writes through the old one's fd. */
    if (arg == 3u) {
        write_file(0, g_execed);
        hal_user_syscall(SYS_REPORT, 4242u, 0u, 0u);
        close_file(0);
        hal_user_syscall(HAL_SYS_EXIT, 5u, 0u, 0u);
    }

    /* arg 4: a program that never yields. It asks for the tick count
     * (a system call) and spins for ten ticks otherwise; only the
     * kernel's preemption gives anything else a turn, and the kernel's
     * own lines show it happening. */
    if (arg == 4u) {
        uint32_t start = hal_user_syscall(K_SYS_TICKS, 0u, 0u, 0u);
        while (hal_user_syscall(K_SYS_TICKS, 0u, 0u, 0u) - start < 10u) {
        }
        hal_user_syscall(SYS_REPORT, 4444u, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 5u, 0u, 0u);
    }

    /* arg 5: directories. "/bin" and "/dev" are directories: reading one
     * returns a name per call and 0 at the end. A file below a directory
     * is a path with more than one component, which the kernel resolves
     * one component at a time. */
    if (arg == 5u) {
        static char buf[64];
        int con = open_file(g_console);
        list_dir(con, "dir /bin:\n", "/bin");
        list_dir(con, "dir /dev:\n", "/dev");
        int motd = open_file("/bin/etc/motd");
        int n = read_file(motd, buf, sizeof buf);
        write_file(con, "motd: ");
        write_file(con, buf);
        close_file(motd);
        hal_user_syscall(SYS_REPORT, (uint32_t)n, 0u, 0u);
        close_file(con);
        hal_user_syscall(HAL_SYS_EXIT, 6u, 0u, 0u);
    }

    /* arg 6: a writable file. "/tmp/hello" is made by the open (the
     * flag K_OPEN_CREAT), written, closed; opened again it reads back
     * what was written, as a file should. The same open on /bin makes
     * nothing (the ROM image is read-only) and a write to a file there
     * returns -1. */
    if (arg == 6u) {
        static char buf[64];
        int con = open_file(g_console);
        int fd = open_create("/tmp/hello");
        write_file(fd, g_ram_text);
        close_file(fd);
        fd = open_file("/tmp/hello");
        int got = read_file(fd, buf, sizeof buf);
        close_file(fd);
        write_file(con, "tmp: ");
        write_file(con, buf);
        /* Writing the ROM image is refused with -1, and so is making a
         * file in it: the counts in the report are 1 for each refusal. */
        int rom = open_file("/bin/etc/motd");
        int refused = (int)write_file(rom, g_ram_text);
        int nofile = open_create("/bin/none");
        hal_user_syscall(SYS_REPORT, (uint32_t)got * 100u + (refused == -1 ? 10u : 0u) +
                                        (nofile == BAD_FD ? 1u : 0u), 0u, 0u);
        close_file(rom);
        close_file(con);
        hal_user_syscall(HAL_SYS_EXIT, 7u, 0u, 0u);
    }

    /* arg 7: the POSIX layer (unix/compat/posix), with its names. dup makes
     * a second descriptor for the console; a pipe carries bytes from
     * one descriptor to another; mmap gives pages the program did not
     * have; a thread runs in this address space and so sees this
     * program's variables; sleep blocks for a second. The report packs
     * the facts: the dup'd fd (1), the pipe's length, the mmap'd word,
     * the thread's writes (2), the slept ticks. */
    if (arg == 7u) {
        static char buf[16];
        int con = open(g_console, O_WRONLY);
        int out = dup(con);
        write(out, g_posix_intro, sizeof g_posix_intro - 1u);
        int fds[2];
        pipe(fds);
        write(fds[1], g_pipe_text, 4u);
        int got = read(fds[0], buf, sizeof buf);
        write(out, "pipe: ", 6u);
        write(out, buf, (size_t)got);
        write(out, "\n", 1u);
        volatile uint32_t *heap = mmap(NULL, 8192u, 0, MAP_ANONYMOUS, -1, 0);
        heap[2047] = 0x5a5au;
        pthread_t t1 = 0, t2 = 0;
        pthread_create(&t1, thread_body, NULL);
        pthread_create(&t2, thread_body, NULL);
        pthread_join(t1, NULL);
        pthread_join(t2, NULL);
        uint32_t t0 = hal_user_syscall(K_SYS_TICKS, 0u, 0u, 0u);
        sleep(1u);
        uint32_t slept = hal_user_syscall(K_SYS_TICKS, 0u, 0u, 0u) - t0;
        write(out, "thread: ", 8u);
        buf[0] = (char)('0' + g_thread_hits);
        buf[1] = '\n';
        write(out, buf, 2u);
        hal_user_syscall(SYS_REPORT, (uint32_t)got * 100000u + heap[2047] + g_thread_hits * 1000u +
                                        slept, 0u, 0u);
        close(fds[0]);
        close(fds[1]);
        close(con);
        close(out);
        hal_user_syscall(HAL_SYS_EXIT, 8u, 0u, 0u);
    }

    /* arg 8: a pipe between two processes. The child sleeps first, so
     * the parent's read finds the pipe empty and waits (k_proc_block);
     * the child's write wakes it. The child then closes its write end
     * and exits, the parent closed its own write end before reading,
     * so the next read is the end of the file: 0. A second pipe with
     * its read end closed: the write is refused, -1, a broken pipe,
     * which the kernel also reports as SIGPIPE. A program that wants the
     * -1 and not the signal ignores it first, as a shell does. The
     * report packs them: the bytes read (4), the end of file (0), the
     * broken pipe (1), and the parent exits with the child's code. */
    if (arg == 8u) {
        static char buf[64];
        int con = open(g_console, O_WRONLY);
        signal(SIGPIPE, SIG_IGN);
        int fds[2];
        pipe(fds);
        pid_t child = fork();
        if (child == 0) {
            close(fds[0]);
            sleep(1u);
            write(fds[1], g_pipe_text, 4u);
            close(fds[1]);
            _exit(3);
        }
        close(fds[1]);
        int got = read(fds[0], buf, sizeof buf);      /* waits for the child */
        write(con, "pipe: ", 6u);
        write(con, buf, (size_t)got);
        write(con, " after a wait\n", 14u);
        int end = read(fds[0], buf, sizeof buf);       /* 0: no writer is left */
        int other[2];
        pipe(other);
        close(other[0]);
        int broken = write(other[1], "x", 1u) == -1;
        int status = 0;
        waitpid(child, &status, 0u);
        hal_user_syscall(SYS_REPORT, (uint32_t)got * 100u + (end == 0 ? 10u : 0u) +
                                        (broken ? 1u : 0u) + (uint32_t)status * 1000u, 0u, 0u);
        close(fds[0]);
        close(other[1]);
        close(con);
        hal_user_syscall(HAL_SYS_EXIT, (uint32_t)status, 0u, 0u);
    }

    /* arg 9: a shell. /bin/sh reads its commands from descriptor 0, so
     * the pipe's read end is dup2'd onto 0 for the child before it
     * execs the shell with one argument. The shell runs echo (three
     * words of arguments reach it), fails to find "nothing" in /bin,
     * and exits on "exit". The parent waits for any child (waitpid with
     * -1), and its report packs the child's id and the shell's code. */
    if (arg == 9u) {
        static char sh_name[] = "sh";
        int con = open(g_console, O_WRONLY);
        int out = dup(con);
        int fds[2];
        pipe(fds);
        pid_t child = fork();
        if (child == 0) {
            dup2(fds[0], 0);
            close(fds[0]);
            close(fds[1]);
            char *sh_args[2];
            sh_args[0] = sh_name;
            sh_args[1] = NULL;
            execv("/bin/sh", sh_args);
            _exit(127);
        }
        close(fds[0]);
        write(fds[1], "echo one two\n", 13u);
        write(fds[1], "nothing\n", 8u);
        write(fds[1], "exit\n", 5u);
        close(fds[1]);
        int status = 0;
        pid_t done = waitpid(-1, &status, 0u);
        write(out, "shell: done\n", 12u);
        hal_user_syscall(SYS_REPORT, (uint32_t)done * 10u + (uint32_t)status, 0u, 0u);
        close(con);
        close(out);
        hal_user_syscall(HAL_SYS_EXIT, 9u, 0u, 0u);
    }

    /* arg 10: a heap and select. sbrk gives two pages above the
     * program's data; both ends of them take a write. Two pipes: the
     * second has a byte in it, so a select on both names it alone. The
     * byte is read, and the parent lets the child go through a third
     * pipe (the child waits for that, so the order is fixed); the child
     * writes into the first, and the select that finds nothing blocks
     * (k_proc_block) until the write wakes it, and names the first alone.
     * The report packs the facts. */
    if (arg == 10u) {
        int con = open(g_console, O_WRONLY);
        char *heap = sbrk(0);
        (void)sbrk(8192);
        heap[0] = 7;
        heap[8191] = 9;
        int a[2], b[2], go[2];
        pipe(a);
        pipe(b);
        pipe(go);
        pid_t writer = fork();
        if (writer == 0) {
            char turn;
            (void)read(go[0], &turn, 1u);   /* the parent's turn is over */
            write(a[1], "y", 1u);
            _exit(1);
        }
        write(b[1], "x", 1u);
        fd_set readers;
        FD_ZERO(&readers);
        FD_SET(a[0], &readers);
        FD_SET(b[0], &readers);
        int first = select(8, &readers, NULL);
        int b_first = (int)FD_ISSET(b[0], &readers);
        int a_first = (int)FD_ISSET(a[0], &readers);
        char drained;
        (void)read(b[0], &drained, 1u);   /* b is empty now */
        write(go[1], "g", 1u);            /* the child may write */
        FD_ZERO(&readers);
        FD_SET(a[0], &readers);
        FD_SET(b[0], &readers);
        int second = select(8, &readers, NULL);   /* waits for the child */
        int a_second = (int)FD_ISSET(a[0], &readers);
        int b_second = (int)FD_ISSET(b[0], &readers);
        int status = 0;
        waitpid(writer, &status, 0u);
        hal_user_syscall(SYS_REPORT,
                         (uint32_t)first * 1000u + (uint32_t)second * 100u + (uint32_t)b_first * 10u +
                             (uint32_t)a_first + (uint32_t)heap[0] + (uint32_t)heap[8191] * 10000u +
                             (uint32_t)(a_second + 100u * b_second) * 100000u,
                         0u, 0u);
        close(con);
        hal_user_syscall(HAL_SYS_EXIT, 10u, 0u, 0u);
    }

    /* Lesson 11: signals. alarm(1) makes the kernel send SIGALRM a
     * second later, while this code spins on the tick count: the
     * handler runs over the loop, between two of its turns. raise() sends
     * SIGUSR1 to this process itself, and the handler runs as the raise
     * returns. Then the default action of SIGTERM: no handler, and the
     * kernel ends the process, reporting it as killed by the signal. */
    if (arg == 11u) {
        int con = open(g_console, O_WRONLY);
        signal(SIGALRM, on_signal);
        signal(SIGUSR1, on_signal);
        alarm(1);
        uint32_t t0 = hal_user_syscall(K_SYS_TICKS, 0u, 0u, 0u);
        while (g_alrm_hits == 0) {
            /* Spinning: only the tick's interrupt, and the signal it
             * brings, can get the kernel's attention for this program. */
        }
        uint32_t t1 = hal_user_syscall(K_SYS_TICKS, 0u, 0u, 0u);
        write(con, g_sig_alrm, sizeof(g_sig_alrm) - 1u);
        (void)raise(SIGUSR1);
        if (g_usr1_hits != 0) {
            write(con, g_sig_usr1, sizeof(g_sig_usr1) - 1u);
        } else {
            write(con, g_sig_none, sizeof(g_sig_none) - 1u);
        }
        hal_user_syscall(SYS_REPORT, (t1 - t0) * 10u + (uint32_t)g_alrm_hits, 0u, 0u);
        signal(SIGTERM, SIG_DFL);
        raise(SIGTERM);
        /* Not reached: the default action of SIGTERM ends the process. */
        write(con, g_sig_none, sizeof(g_sig_none) - 1u);
        close(con);
        hal_user_syscall(HAL_SYS_EXIT, 11u, 0u, 0u);
    }

    if (arg == 12u) {
        /* Directories, the working directory and removal. Every step adds
         * a bit to the report, so a missing bit says which one failed:
         * a directory is made once (1) and not twice (2), a file is
         * written in it, the directory becomes the working directory (4)
         * and the file is read by its name alone (8), then through ".."
         * and "." from the directory above (16), the root is entered
         * again (32), the directory is not unlinked as a file (64) and
         * not removed while it holds a file (128), the file goes (256)
         * and is gone (512), the directory goes (1024) and is gone (2048). */
        int con = open(g_console, O_WRONLY);
        static char buf[8];
        uint32_t r = 0u;
        r += (mkdir("/tmp/d12") == 0) ? 1u : 0u;
        r += (mkdir("/tmp/d12") == -1) ? 2u : 0u;
        int fd = open("/tmp/d12/f.txt", O_WRONLY | O_CREAT);
        (void)write(fd, "abc", 3u);
        close(fd);
        r += (chdir("/tmp/d12") == 0) ? 4u : 0u;
        fd = open("f.txt", O_RDONLY);
        int n = read(fd, buf, sizeof(buf));
        close(fd);
        r += (n == 3 && buf[0] == 'a' && buf[2] == 'c') ? 8u : 0u;
        fd = open("../d12/./f.txt", O_RDONLY);
        r += (fd != -1) ? 16u : 0u;
        close(fd);
        r += (chdir("/") == 0) ? 32u : 0u;
        r += (unlink("/tmp/d12") == -1) ? 64u : 0u;
        r += (rmdir("/tmp/d12") == -1) ? 128u : 0u;
        r += (unlink("/tmp/d12/f.txt") == 0) ? 256u : 0u;
        r += (open("/tmp/d12/f.txt", O_RDONLY) == -1) ? 512u : 0u;
        r += (rmdir("/tmp/d12") == 0) ? 1024u : 0u;
        r += (rmdir("/tmp/d12") == -1) ? 2048u : 0u;
        write(con, g_dirs, sizeof(g_dirs) - 1u);
        close(con);
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 12u, 0u, 0u);
    }

    /* arg 13: the shell as a shell. A script goes in through one pipe and
     * everything the shell writes comes back through another, so the
     * program can look at it: "cd" into /tmp, a directory, a quoted
     * word written to a file (the two blanks kept), the file read back
     * through "<", a pipeline "echo piped | cat", a job in the
     * background writing a file, and "exit" after the shell has waited
     * for it. The report has one bit per fact: the quoted word came back
     * (1), the pipeline's output (2), seven prompts (4), the file holds
     * the word (8), the background job's file holds its word (16), the
     * shell's code is 0 (32). */
    if (arg == 13u) {
        static char sh_name[] = "sh";
        static char script[] = "cd /tmp\nmkdir d\necho \"hello  world\" > d/out.txt\ncat < d/out.txt\n"
                               "echo piped | cat\necho bg > d/b.txt &\nexit\n";
        static char out[256];
        static char buf[32];
        int con = open(g_console, O_WRONLY);
        int in_pipe[2], out_pipe[2];
        pipe(in_pipe);
        pipe(out_pipe);
        pid_t child = fork();
        if (child == 0) {
            dup2(in_pipe[0], 0);
            close(in_pipe[0]);
            close(in_pipe[1]);
            dup2(out_pipe[1], 1);
            close(out_pipe[0]);
            close(out_pipe[1]);
            char *sh_args[2];
            sh_args[0] = sh_name;
            sh_args[1] = NULL;
            execv("/bin/sh", sh_args);
            _exit(127);
        }
        close(in_pipe[0]);
        close(out_pipe[1]);
        /* A pipe holds 64 bytes and a write of more is refused: the script
         * goes in one line at a time. */
        for (const char *s = script; *s != '\0';) {
            unsigned n = 0u;
            while (s[n] != '\0' && s[n++] != '\n') {
            }
            (void)write(in_pipe[1], s, n);
            s += n;
        }
        close(in_pipe[1]);
        int status = 1;
        waitpid(child, &status, 0u);
        int total = read(out_pipe[0], out, sizeof(out) - 1u);
        close(out_pipe[0]);
        if (total < 0) {
            total = 0;
        }
        out[total] = '\0';
        uint32_t r = 0u;
        if (find_in(out, total, "hello  world\n") != NULL) {
            r += 1u;
        }
        if (find_in(out, total, "piped\n") != NULL) {
            r += 2u;
        }
        unsigned prompts = 0u;
        for (int i = 0; i + 1 < total; i++) {
            if (out[i] == '$' && out[i + 1] == ' ') {
                prompts++;
            }
        }
        if (prompts == 7u) {
            r += 4u;
        }
        int fd = open("/tmp/d/out.txt", O_RDONLY);
        int n = read(fd, buf, sizeof(buf));
        close(fd);
        if (n == 13 && buf[0] == 'h' && buf[5] == ' ' && buf[6] == ' ' && buf[7] == 'w' && buf[12] == '\n') {
            r += 8u;
        }
        fd = open("/tmp/d/b.txt", O_RDONLY);
        n = read(fd, buf, sizeof(buf));
        close(fd);
        if (n == 3 && buf[0] == 'b' && buf[1] == 'g' && buf[2] == '\n') {
            r += 16u;
        }
        if (status == 0) {
            r += 32u;
        }
        write(con, g_shell, sizeof(g_shell) - 1u);
        close(con);
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 13u, 0u, 0u);
    }

    /* Lesson 14: stat, a directory listing, the heap and ls. The report
     * has one bit per fact: /bin/echo is a file with bytes (1), "/" is a
     * directory (2), /dev/console is a device (4), a path that is not
     * there is -1 (8), a directory made and listed has the one file put
     * in it (16), a freed block is the one malloc gives next (32),
     * calloc gives zeros (64), realloc keeps the bytes (128), ls through
     * a pipe names the file with its size (256), and the heap grew to
     * hold it all (512). */
    if (arg == 14u) {
        int con = open(g_console, O_WRONLY);
        static struct stat st;
        static const char echo_path[] = "/bin/echo";
        static const char root_path[] = "/";
        static const char no_path[] = "/no/such";
        static const char dir_path[] = "/tmp/l14";
        static const char file_path[] = "/tmp/l14/f.txt";
        uint32_t r = 0u;
        if (stat(echo_path, &st) == 0 && st.st_mode == S_IFREG && st.st_size > 0u) {
            r += 1u;
        }
        if (stat(root_path, &st) == 0 && st.st_mode == S_IFDIR) {
            r += 2u;
        }
        if (stat(g_console, &st) == 0 && st.st_mode == S_IFCHR) {
            r += 4u;
        }
        st.st_mode = 0u;
        if (stat(no_path, &st) == -1 && st.st_mode == 0u) {
            r += 8u;
        }
        /* A directory of the program's own, one file in it, listed by
         * name: one entry, and it is the file. */
        if (mkdir(dir_path) == 0) {
            int fd = open(file_path, O_WRONLY | O_CREAT | O_TRUNC);
            (void)write(fd, g_pipe_text, 4u);
            (void)write(fd, "!", 1u);
            close(fd);
            unsigned entries = 0u;
            unsigned named = 0u;
            DIR *dir = opendir(dir_path);
            struct dirent *entry;
            while (dir != NULL && (entry = readdir(dir)) != NULL) {
                entries++;
                if (find_in(entry->d_name, (int)sizeof(entry->d_name), "f.txt") != NULL) {
                    named++;
                }
            }
            closedir(dir);
            if (entries == 1u && named == 1u && stat(file_path, &st) == 0 && st.st_size == 5u) {
                r += 16u;
            }
        }
        /* The heap: a block freed is the one given next, calloc gives
         * zeros, realloc keeps what was there, and the heap grew. */
        void *brk_before = sbrk(0);
        char *a = malloc(20u);
        if (a != NULL) {
            for (unsigned i = 0u; i < 20u; i++) {
                a[i] = (char)('a' + i);
            }
        }
        free(a);
        char *b = malloc(20u);
        if (a != NULL && b == a) {
            r += 32u;
        }
        char *c = calloc(8u, 4u);
        unsigned zeros = 0u;
        if (c != NULL) {
            for (unsigned i = 0u; i < 32u; i++) {
                zeros += c[i] == 0 ? 1u : 0u;
            }
            if (zeros == 32u) {
                r += 64u;
            }
        }
        char *d = realloc(b, 200u);
        unsigned kept = 0u;
        if (d != NULL) {
            for (unsigned i = 0u; i < 20u; i++) {
                kept += d[i] == (char)('a' + i) ? 1u : 0u;
            }
            if (kept == 20u) {
                r += 128u;
            }
        }
        free(c);
        free(d);
        /* ls on the directory, its output on a pipe. */
        static const char ls_path[] = "/bin/ls";
        static char ls_name[] = "ls";
        static char out[64];
        int out_pipe[2];
        pipe(out_pipe);
        pid_t ls = fork();
        if (ls == 0) {
            char *ls_args[3];
            ls_args[0] = ls_name;
            ls_args[1] = (char *)dir_path;
            ls_args[2] = NULL;
            /* The pipe's write end on 1. The read end is closed first and
             * the write end after, each only when it is not 1 already: a
             * descriptor number is not fixed here (the lesson program
             * has no 0, 1 and 2 to begin with, so the pipe may be on 1). */
            if (out_pipe[0] != 1) {
                close(out_pipe[0]);
            }
            if (out_pipe[1] != 1) {
                dup2(out_pipe[1], 1);
                close(out_pipe[1]);
            }
            execv(ls_path, ls_args);
            _exit(127);
        }
        close(out_pipe[1]);
        int status = 1;
        waitpid(ls, &status, 0u);
        int total = read(out_pipe[0], out, sizeof(out) - 1u);
        close(out_pipe[0]);
        if (total < 0) {
            total = 0;
        }
        out[total] = '\0';
        if (status == 0 && find_in(out, total, "f.txt 5\n") != NULL) {
            r += 256u;
        }
        if (sbrk(0) != brk_before) {
            r += 512u;
        }
        unlink(file_path);
        rmdir(dir_path);
        write(con, g_stat, sizeof(g_stat) - 1u);
        close(con);
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 14u, 0u, 0u);
    }

    /* Lesson 15: a disk. /dev/vblk is the virtio-blk device as a block
     * device file: its bytes are read and written by position like a
     * file's, a whole sector at a time under it. One bit per fact: stat
     * says it is a block device of the disk's size (1, 2), the label the
     * build wrote into sector 0 is what is read at position 0 (4), it is
     * listed under /dev (8), a write at a sector and a read back at an
     * offset in it agree (16), a write that ends past a sector's end
     * lands in two sectors (32), a write in the middle of a sector leaves
     * the rest of the sector as it was (64), the end of the disk is its
     * size and reading there finds it (128), a position before the start
     * and a position on a pipe are refused (256), and a second
     * descriptor of the same disk starts at 0 and sees what the first
     * wrote (512). The disk holds the Bellows file system (arg 16) in its
     * first sectors, so this lesson's own writes go to the last sectors
     * of the disk, which the image leaves alone. */
    if (arg == 15u) {
        int con = open(g_console, O_WRONLY);
        static const char disk_path[] = "/dev/vblk";
        static const char dev_dir[] = "/dev";
        static const char label[] = "BELLOWS-FS1";
        static const char five[] = "block five";
        static struct stat st;
        static char buf[32];
        uint32_t r = 0u;
        uint32_t disk_bytes = 2048u * 512u;
        uint32_t base = 2040u * 512u;   /* the first of the last sectors */
        int fd = open(disk_path, O_RDWR);
        if (stat(disk_path, &st) == 0 && st.st_mode == S_IFBLK) {
            r += 1u;
        }
        if (st.st_size == disk_bytes) {
            r += 2u;
        }
        if (fd >= 0 && read(fd, buf, 16u) == 16 && find_in(buf, 16, label) != NULL) {
            r += 4u;
        }
        DIR *dir = opendir(dev_dir);
        struct dirent *entry;
        unsigned named = 0u;
        while (dir != NULL && (entry = readdir(dir)) != NULL) {
            named += find_in(entry->d_name, (int)sizeof(entry->d_name), "vblk") != NULL ? 1u : 0u;
        }
        closedir(dir);
        if (named == 1u) {
            r += 8u;
        }
        /* Sector base: the position comes from lseek, the write takes the
         * bytes at it, and a read at an offset in the sector sees part
         * of them. */
        if (lseek(fd, base, SEEK_SET) == (long)base && write(fd, five, 10u) == 10 &&
            lseek(fd, base + 3u, SEEK_SET) == (long)(base + 3u) && read(fd, buf, 7u) == 7 &&
            find_in(buf, 7, "ck five") != NULL) {
            r += 16u;
        }
        /* A write that starts three bytes before a sector's end lands in
         * two sectors: a read across the same end gives the four bytes,
         * and the first byte of the next sector is the last of them. */
        if (lseek(fd, base + 512u + 509u, SEEK_SET) == (long)(base + 512u + 509u) &&
            write(fd, "END!", 4u) == 4 && lseek(fd, base + 512u + 509u, SEEK_SET) >= 0 &&
            read(fd, buf, 4u) == 4 && find_in(buf, 4, "END!") != NULL &&
            lseek(fd, base + 2u * 512u, SEEK_SET) == (long)(base + 2u * 512u) &&
            read(fd, buf, 1u) == 1 && buf[0] == '!') {
            r += 32u;
        }
        /* A write in the middle of a sector changes those bytes alone:
         * the byte before and the one after stay zero, as the image made
         * them. */
        if (lseek(fd, base + 3u * 512u + 1u, SEEK_SET) == (long)(base + 3u * 512u + 1u) &&
            write(fd, "odd!", 4u) == 4 && lseek(fd, base + 3u * 512u, SEEK_SET) == (long)(base + 3u * 512u) &&
            read(fd, buf, 6u) == 6 && buf[0] == 0 && buf[5] == 0 &&
            find_in(buf + 1, 4, "odd!") != NULL) {
            r += 64u;
        }
        long end = lseek(fd, 0, SEEK_END);
        if (end == (long)disk_bytes && read(fd, buf, 1u) == 0) {
            r += 128u;
        }
        int pipe_fds[2];
        pipe(pipe_fds);
        if (lseek(fd, -1, SEEK_SET) == -1 && lseek(pipe_fds[0], 0, SEEK_SET) == -1) {
            r += 256u;
        }
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        /* A second descriptor: its position is its own, so it reads the
         * label; the medium is the same one, so the sector the first
         * descriptor wrote holds what it wrote into it. */
        int fd2 = open(disk_path, O_RDONLY);
        if (fd2 >= 0 && read(fd2, buf, 16u) == 16 && find_in(buf, 16, label) != NULL &&
            lseek(fd2, (long)base, SEEK_SET) == (long)base && read(fd2, buf, 10u) == 10 &&
            find_in(buf, 10, five) != NULL) {
            r += 512u;
        }
        close(fd2);
        close(fd);
        write(con, g_disk, sizeof(g_disk) - 1u);
        close(con);
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 15u, 0u, 0u);
    }

    /* The file system on the disk (k_diskfs.c), mounted at /disk: what
     * the build tool wrote into the image is there (/disk is a directory,
     * /disk/motd has its size and its bytes, /disk/etc/version its bytes,
     * 1, 2, 4, 2048), and what the program writes is in the file system's
     * blocks on the disk: a directory made, a file created and grown to
     * 600 bytes (8), read back where it was written (16) and listed in
     * its directory (32), unlinked and made again under the same name,
     * which reads only the new bytes (64), a directory that is not empty
     * is not removed (128) and one that is, is (256), a file of 7 blocks
     * reaches the block the inode names only through its indirect block,
     * so the last direct block's end and the first indirect byte are read
     * across (512) and a byte deep in the indirect block is read (1024),
     * a write past the largest file is refused and leaves the file as it
     * was (4096). The kernel's test then looks for "d1" and "f.txt" in
     * the image file itself (tools/build.rkt, disk-image-has?). */
    if (arg == 16u) {
        int con = open(g_console, O_WRONLY);
        static const char root[] = "/disk";
        static const char motd_path[] = "/disk/motd";
        static const char motd[] = "hello from the disk\n";
        static const char ver_path[] = "/disk/etc/version";
        static const char ver[] = "disk image 1\n";
        static const char d1[] = "/disk/d1";
        static const char f1[] = "/disk/d1/f.txt";
        static const char d2[] = "/disk/d2";
        static const char big[] = "/disk/big.txt";
        static const char again[] = "second\n";
        static struct stat st;
        static char buf[128];
        uint32_t r = 0u;
        if (stat(root, &st) == 0 && st.st_mode == S_IFDIR) {
            r += 1u;
        }
        if (stat(motd_path, &st) == 0 && st.st_size == sizeof(motd) - 1u) {
            r += 2u;
        }
        int fd = open(motd_path, O_RDONLY);
        if (fd >= 0 && read(fd, buf, sizeof(motd) - 1u) == (int)(sizeof(motd) - 1u) &&
            find_in(buf, (int)(sizeof(motd) - 1u), motd) != NULL && read(fd, buf, 1u) == 0) {
            r += 4u;
        }
        close(fd);
        /* A directory, a file in it, grown by five writes of 120 bytes,
         * each of one letter. */
        if (mkdir(d1) == 0) {
            fd = open(f1, O_RDWR | O_CREAT);
            uint32_t written = 0u;
            for (unsigned i = 0u; i < 5u; i++) {
                for (unsigned j = 0u; j < 120u; j++) {
                    buf[j] = (char)('A' + i);
                }
                written += (uint32_t)write(fd, buf, 120u);
            }
            close(fd);
            if (written == 600u && stat(f1, &st) == 0 && st.st_size == 600u && st.st_mode == S_IFREG) {
                r += 8u;
            }
        }
        fd = open(f1, O_RDONLY);
        /* Byte 119 is the last of the first write and byte 120 the first
         * of the second: a read across the two writes gives both letters,
         * and a read at the end of the file finds nothing. */
        if (fd >= 0 && lseek(fd, 119, SEEK_SET) == 119 && read(fd, buf, 3u) == 3 &&
            buf[0] == 'A' && buf[1] == 'B' && buf[2] == 'B' && lseek(fd, 600, SEEK_SET) == 600 &&
            read(fd, buf, 1u) == 0) {
            r += 16u;
        }
        close(fd);
        DIR *dir = opendir(d1);
        struct dirent *entry;
        unsigned entries = 0u;
        int seen = 0;
        while (dir != NULL && (entry = readdir(dir)) != NULL) {
            entries++;
            seen += find_in(entry->d_name, (int)sizeof(entry->d_name), "f.txt") != NULL ? 1 : 0;
        }
        closedir(dir);
        list_dir(con, "dir /disk/d1:", d1);
        if (entries == 1u && seen == 1) {
            r += 32u;
        }
        /* Unlinked and made again under the same name: the new file has
         * only what was written to it. */
        fd = -1;
        int fresh = -1;
        if (unlink(f1) == 0 && stat(f1, &st) == -1) {
            fd = open(f1, O_RDWR | O_CREAT);
            fresh = (int)write(fd, again, sizeof(again) - 1u);
            close(fd);
            fd = open(f1, O_RDONLY);
        }
        if (fd >= 0 && fresh == (int)(sizeof(again) - 1u) && read(fd, buf, 16u) == (int)(sizeof(again) - 1u) &&
            find_in(buf, (int)(sizeof(again) - 1u), again) != NULL && stat(f1, &st) == 0 &&
            st.st_size == sizeof(again) - 1u) {
            r += 64u;
        }
        close(fd);
        /* A directory with a file in it stays (128); an empty one goes (256). */
        if (rmdir(d1) == -1) {
            r += 128u;
        }
        if (mkdir(d2) == 0 && rmdir(d2) == 0 && stat(d2, &st) == -1) {
            r += 256u;
        }
        /* Seven blocks: 5 direct, 2 through the indirect block. Each
         * write is 128 bytes of one letter, 28 of them, the letter from
         * the write's number. */
        fd = open(big, O_RDWR | O_CREAT);
        uint32_t written = 0u;
        for (unsigned i = 0u; i < 28u; i++) {
            for (unsigned j = 0u; j < 128u; j++) {
                buf[j] = (char)('a' + i);
            }
            written += (uint32_t)write(fd, buf, 128u);
        }
        if (written == 3584u && stat(big, &st) == 0 && st.st_size == 3584) {
            /* The last byte of the fifth block is in write 19 and the
             * first byte of the sixth in write 20. */
            if (lseek(fd, 5u * 512u - 1u, SEEK_SET) == 5u * 512u - 1 && read(fd, buf, 3u) == 3 &&
                buf[0] == 't' && buf[1] == 'u' && buf[2] == 'u') {
                r += 512u;
            }
            /* Byte 6 * 512 + 5 is in write 24. */
            if (lseek(fd, 6u * 512u + 5u, SEEK_SET) == 6u * 512u + 5 && read(fd, buf, 7u) == 7) {
                unsigned ok = 0u;
                for (unsigned j = 0u; j < 7u; j++) {
                    ok += buf[j] == 'y' ? 1u : 0u;
                }
                r += ok == 7u ? 1024u : 0u;
            }
            /* Past the largest file: refused, and the file keeps its size. */
            if (lseek(fd, 68096, SEEK_SET) == 68096 && write(fd, "x", 1u) == -1 &&
                stat(big, &st) == 0 && st.st_size == 3584) {
                r += 4096u;
            }
        }
        close(fd);
        /* What the build tool wrote, read by the kernel's code: the two
         * agree on the format. */
        fd = open(ver_path, O_RDONLY);
        if (fd >= 0 && read(fd, buf, sizeof(ver) - 1u) == (int)(sizeof(ver) - 1u) &&
            find_in(buf, (int)(sizeof(ver) - 1u), ver) != NULL && read(fd, buf, 1u) == 0) {
            r += 2048u;
        }
        close(fd);
        write(con, g_diskfs, sizeof(g_diskfs) - 1u);
        close(con);
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 16u, 0u, 0u);
    }

    /* A program on the disk. A program was a file in the ROM image, whose
     * bytes are in place; the kernel now loads a program from any file
     * system: the ELF headers are read through the vnode, and every
     * segment's bytes are read into the pages it gets (k_elf_load_file,
     * k_proc.c). The lesson copies /bin/echo to the disk one buffer at a
     * time (1: the copy has the size, 2: its first bytes are the ELF
     * magic), makes the console its fd 1 as the shell does, and execs
     * the copy with an argument vector: what runs then is the copy, and
     * the kernel's test looks for its directory entry in the disk image
     * (tools/build.rkt, disk-image-has?), which is what makes it a
     * program that is still there after a reset. */
    if (arg == 17u) {
        static const char from[] = "/bin/echo";
        static const char to[] = "/disk/echo";
        static char buf[128];
        static struct stat st;
        uint32_t r = 0u;
        int src = open(from, O_RDONLY);
        int dst = open(to, O_WRONLY | O_CREAT);
        uint32_t copied = 0u;
        int n;
        while ((n = read(src, buf, sizeof buf)) > 0) {
            uint32_t done = 0u;
            while (done < (uint32_t)n) {
                int w = write(dst, buf + done, (size_t)(n - (int)done));
                if (w <= 0) {
                    break;
                }
                done += (uint32_t)w;
            }
            copied += done;
        }
        close(src);
        close(dst);
        if (stat(from, &st) == 0 && copied == (uint32_t)st.st_size && stat(to, &st) == 0 &&
            copied == (uint32_t)st.st_size) {
            r += 1u;
        }
        int chk = open(to, O_RDONLY);
        if (read(chk, buf, 4u) == 4 && buf[0] == 0x7f && buf[1] == 'E' && buf[2] == 'L' && buf[3] == 'F') {
            r += 2u;
        }
        close(chk);
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        int con = open(g_console, O_WRONLY);
        dup2(con, 1);
        static char arg0[] = "echo";
        static char arg1[] = "from the disk";
        static char *argv[3];
        argv[0] = arg0;
        argv[1] = arg1;
        argv[2] = NULL;
        execv(to, argv);
        /* Only reached when the exec failed. */
        write(con, "exec of /disk/echo failed\n", 26);
        close(con);
        hal_user_syscall(HAL_SYS_EXIT, 17u, 0u, 0u);
    }

    /* The environment: a NULL-ended array of "NAME=value" strings that
     * execve copies onto the new program's stack, where it starts with
     * the array's address in r2 and keeps it in environ (unistd.h). Here
     * the lesson checks its own environ first (1: getenv finds a name,
     * 20: a name that is not set gives NULL), then execs /bin/env, which
     * writes what it was given: the two lines are in the test's log. */
    if (arg == 18u) {
        static char e0[] = "HOME=/disk";
        static char e1[] = "LESSON=18";
        static char *envp[3];
        static char arg0[] = "env";
        static char *argv[2];
        static const char home[] = "HOME";
        static const char missing[] = "NOT_SET";
        uint32_t r = 0u;
        envp[0] = e0;
        envp[1] = e1;
        envp[2] = NULL;
        environ = envp;   /* the same array is this program's environment */
        const char *v = getenv(home);
        if (v != NULL && v[0] == '/' && v[1] == 'd') {
            r += 1u;
        }
        if (getenv(missing) == NULL) {
            r += 20u;
        }
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        int con = open(g_console, O_WRONLY);
        dup2(con, 1);
        argv[0] = arg0;
        argv[1] = NULL;
        execve("/bin/env", argv, envp);
        /* Only reached when the exec failed. */
        write(con, "exec of /bin/env failed\n", 24);
        close(con);
        hal_user_syscall(HAL_SYS_EXIT, 18u, 0u, 0u);
    }

    /* Names of a file on the disk: rename moves the entry (what the new
     * name named is removed first), link makes a second entry for the
     * same inode, and the file is gone when the last name is. A
     * descriptor holds the file, not the name, so one opened before a
     * rename reads on after it; a name is not removed under an open
     * descriptor (unlink and rename refuse it). Refused, with -1: a
     * directory into itself, a rename across two file systems, a link
     * to a directory. The lesson's report has one bit per check, 1023
     * when all pass. */
    if (arg == 19u) {
        static const char a[] = "/disk/a.txt";
        static const char b[] = "/disk/b.txt";
        static const char c[] = "/disk/c.txt";
        static const char d[] = "/disk/d.txt";
        static const char dir[] = "/disk/dir19";
        static const char inside[] = "/disk/dir19/in";
        static const char other[] = "/tmp/linked";
        static const char text[] = "hello";
        static char buf[16];
        static struct stat st1;
        static struct stat st2;
        uint32_t r = 0u;
        int fd = open(a, O_WRONLY | O_CREAT | O_TRUNC);
        (void)write(fd, text, 5u);
        close(fd);
        /* The descriptor is open across the rename. */
        int kept = open(a, O_RDONLY);
        int moved = rename(a, b);
        int probe = open(b, O_RDONLY);
        if (moved == 0 && open(a, O_RDONLY) < 0 && probe >= 0) {
            r += 1u;
        }
        close(probe);
        if (read(kept, buf, 5u) == 5 && same(buf, text, 5u)) {
            r += 2u;
        }
        close(kept);
        if (link(b, c) == 0 && stat(b, &st1) == 0 && stat(c, &st2) == 0 &&
            st1.st_size == 5u && st2.st_size == 5u) {
            r += 4u;
        }
        /* A name is not removed under an open descriptor (the same
         * refusal as unlink): the file is closed first. */
        int via_c = open(c, O_RDONLY);
        if (unlink(b) != 0) {
            r += 8u;   /* refused: a descriptor holds a name of the file */
        }
        close(via_c);
        /* The last name goes only when no descriptor holds the file:
         * the check reads through a descriptor opened after the
         * removal, which finds the file through its other name. */
        if (unlink(b) == 0) {
            int chk = open(c, O_RDONLY);
            if (read(chk, buf, 5u) == 5 && same(buf, text, 5u)) {
                r += 16u;
            }
            close(chk);
        }
        int over = open(d, O_WRONLY | O_CREAT | O_TRUNC);
        (void)write(over, "x", 1u);
        close(over);
        int held = open(d, O_RDONLY);
        if (rename(c, d) != 0) {
            r += 32u;   /* refused: what the new name names is open */
        }
        close(held);
        if (rename(c, d) == 0 && open(c, O_RDONLY) < 0) {
            int after = open(d, O_RDONLY);
            if (read(after, buf, 5u) == 5 && same(buf, text, 5u)) {
                r += 64u;
            }
            close(after);
        }
        if (mkdir(dir) == 0 && rename(dir, inside) != 0) {
            r += 128u;
        }
        probe = open(d, O_RDONLY);
        if (rename(d, other) != 0 && probe >= 0) {
            r += 256u;
        }
        close(probe);
        if (link(dir, c) != 0) {
            r += 512u;
        }
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 19u, 0u, 0u);
    }

    /* Lesson 20: a file in memory. The ten bytes of a file are mapped
     * shared, read through the mapping, changed through it, and the
     * change is in the file after munmap (written back page by page). A
     * private mapping's change stays in the process. A page past the
     * end of the file reads as zero. The mapping names the file, not
     * the descriptor: the pages are touched after the descriptor is
     * closed. A space holds four mappings (K_SPACE_FMAPS): the fifth is
     * refused, and is accepted after one is unmapped. An offset that is
     * not a multiple of the page size is refused. One bit per check,
     * 255 when all pass. */
    if (arg == 20u) {
        static const char path[] = "/disk/mapped20";
        static const char text[] = "0123456789";
        static char buf[16];
        uint32_t r = 0u;
        int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC);
        (void)write(fd, text, 10u);
        close(fd);
        fd = open(path, O_RDWR);
        volatile char *shared = mmap(NULL, 4096u, 0, MAP_SHARED, fd, 0);
        if (shared != MAP_FAILED && shared[0] == '0' && shared[9] == '9') {
            r += 1u;
        }
        shared[0] = 'X';
        (void)munmap((void *)shared, 4096u);
        if (lseek(fd, 0, 0) == 0 && read(fd, buf, 10u) == 10 && buf[0] == 'X' && buf[1] == '1' && buf[9] == '9') {
            r += 2u;
        }
        volatile char *priv = mmap(NULL, 4096u, 0, MAP_PRIVATE, fd, 0);
        priv[1] = 'Y';
        (void)munmap((void *)priv, 4096u);
        if (lseek(fd, 0, 0) == 0 && read(fd, buf, 10u) == 10 && buf[1] == '1') {
            r += 4u;
        }
        volatile char *tail = mmap(NULL, 8192u, 0, MAP_SHARED, fd, 0);
        if (tail != MAP_FAILED && tail[4096] == 0 && tail[8191] == 0) {
            r += 8u;
        }
        (void)munmap((void *)tail, 8192u);
        /* The descriptor goes before the pages are touched: the mapping
         * keeps the file's own identity, not the open descriptor. */
        volatile char *late = mmap(NULL, 4096u, 0, MAP_SHARED, fd, 0);
        close(fd);
        late[2] = 'Z';
        (void)munmap((void *)late, 4096u);
        fd = open(path, O_RDONLY);
        if (lseek(fd, 0, 0) == 0 && read(fd, buf, 10u) == 10 && buf[2] == 'Z') {
            r += 16u;
        }
        close(fd);
        if (mmap(NULL, 4096u, 0, MAP_SHARED, 0, 1) == MAP_FAILED) {
            r += 128u;   /* the offset is not a multiple of the page size */
        }
        fd = open(path, O_RDONLY);
        void *four[4];
        unsigned made = 0u;
        for (unsigned i = 0u; i < 4u; i++) {
            four[i] = mmap(NULL, 4096u, 0, MAP_PRIVATE, fd, 0);
            if (four[i] != MAP_FAILED) {
                made++;
            }
        }
        if (made == 4u && mmap(NULL, 4096u, 0, MAP_PRIVATE, fd, 0) == MAP_FAILED) {
            r += 32u;   /* the fifth: the space has four mapping records */
        }
        if (munmap(four[2], 4096u) == 0 && mmap(NULL, 4096u, 0, MAP_PRIVATE, fd, 0) != MAP_FAILED) {
            r += 64u;
        }
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 20u, 0u, 0u);
    }

    /* Lesson 21: mutual exclusion and waiting between threads, built in
     * the program over the kernel's one word-compare-and-sleep (the
     * futex). Two threads add 50 each to a counter with a yield between
     * the read and the write: without the mutex updates are lost, with
     * it the count is 100. A consumer thread waits on a condition
     * variable until the producer (this process) sets the data and
     * signals; the mutex and the condition are words in this process's
     * memory, so the kernel keeps no object for them. A futex wait on a
     * word that does not hold the expected value answers -1 at once,
     * and a wake with no waiter wakes nobody. One bit per check, 31
     * when all pass. */
    if (arg == 21u) {
        pthread_t t1 = 0, t2 = 0;
        uint32_t r = 0u;
        (void)pthread_create(&t1, thread_add, NULL);
        (void)pthread_create(&t2, thread_add, NULL);
        (void)pthread_join(t1, NULL);
        (void)pthread_join(t2, NULL);
        if (g_count < 100u) {
            r += 1u;   /* the lost updates: fewer than 100 adds landed */
        }
        g_count = 0u;
        (void)pthread_create(&t1, thread_add, (void *)1);
        (void)pthread_create(&t2, thread_add, (void *)1);
        (void)pthread_join(t1, NULL);
        (void)pthread_join(t2, NULL);
        if (g_count == 100u) {
            r += 2u;
        }
        (void)pthread_create(&t1, thread_consumer, NULL);
        (void)sched_yield();
        (void)pthread_mutex_lock(&g_mutex);
        g_data = 77u;
        g_ready = 1u;
        (void)pthread_cond_signal(&g_cond);
        (void)pthread_mutex_unlock(&g_mutex);
        (void)pthread_join(t1, NULL);
        if (g_data == 78u && g_ready == 0u) {
            r += 4u;
        }
        volatile uint32_t word = 0u;
        if (futex_wait(&word, 123u) == -1) {
            r += 8u;   /* the word is not what the caller saw: no sleep */
        }
        if (futex_wake(&word, 1) == 0) {
            r += 16u;  /* nobody waits there */
        }
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 21u, 0u, 0u);
    }

    /* Lesson 22: the page cache. A file of three pages is written and
     * mapped shared. The mapping's pages are the cache's pages, so what
     * the descriptor writes at offset 100 is what the mapping reads at
     * 100, and the other way round, before the munmap. A read of the
     * whole file through a new descriptor gives every byte as it was
     * left, through the mapping and through the descriptor. A file made
     * empty (O_TRUNC) starts over: its old pages are not the new file's.
     * Two files of sixteen pages each, read one after the other and the
     * first again, fill the cache (thirty-two pages) and push pages out;
     * the bytes are the same after the push. One bit per check, 63 when
     * all pass. */
    if (arg == 22u) {
        static const char path[] = "/disk/page22";
        static const char wide_a[] = "/disk/wide22a";
        static const char wide_b[] = "/disk/wide22b";
        static uint8_t buf[128];
        uint32_t r = 0u;
        int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC);
        for (uint32_t off = 0u; off < 12288u; off += 128u) {
            for (unsigned i = 0u; i < 128u; i++) {
                buf[i] = (uint8_t)pattern(off + i);
            }
            (void)write(fd, buf, 128u);
        }
        close(fd);
        fd = open(path, O_RDWR);
        volatile uint8_t *m = mmap(NULL, 8192u, 0, MAP_SHARED, fd, 0);
        if (m != MAP_FAILED && m[0] == (uint8_t)pattern(0u) && m[4099] == (uint8_t)pattern(4099u) &&
            m[8191] == (uint8_t)pattern(8191u)) {
            r += 1u;
        }
        /* The descriptor writes into the page the mapping shows. */
        if (lseek(fd, 100, 0) == 100 && write(fd, "QQQQ", 4u) == 4 && m[100] == 'Q' && m[104] == (uint8_t)pattern(104u)) {
            r += 2u;
        }
        /* The mapping writes into the page the descriptor reads. */
        m[200] = 'W';
        m[5000] = 'M';
        if (lseek(fd, 200, 0) == 200 && read(fd, buf, 1u) == 1 && buf[0] == 'W' &&
            lseek(fd, 5000, 0) == 5000 && read(fd, buf, 1u) == 1 && buf[0] == 'M') {
            r += 4u;
        }
        (void)munmap((void *)m, 8192u);
        close(fd);
        /* Everything as it was left, through a descriptor of its own. */
        fd = open(path, O_RDONLY);
        int all = 1;
        for (uint32_t off = 0u; off < 12288u && all; off += 128u) {
            if (read(fd, buf, 128u) != 128) {
                all = false;
                break;
            }
            for (unsigned i = 0u; i < 128u; i++) {
                uint32_t at = off + i;
                char want = (at >= 100u && at < 104u) ? 'Q' : (at == 200u) ? 'W' : (at == 5000u) ? 'M' : pattern(at);
                if ((char)buf[i] != want) {
                    all = false;
                }
            }
        }
        if (all) {
            r += 8u;
        }
        close(fd);
        /* Made empty: the new file is not the old one's pages. */
        fd = open(path, O_WRONLY | O_TRUNC);
        (void)write(fd, "abc", 3u);
        close(fd);
        fd = open(path, O_RDONLY);
        if (read(fd, buf, 128u) == 3 && buf[0] == 'a' && buf[1] == 'b' && buf[2] == 'c' && read(fd, buf, 8u) == 0) {
            r += 16u;
        }
        close(fd);
        /* More pages than the cache holds: the bytes survive the push. */
        for (unsigned which = 0u; which < 2u; which++) {
            fd = open(which == 0u ? wide_a : wide_b, O_WRONLY | O_CREAT | O_TRUNC);
            for (uint32_t off = 0u; off < 65536u; off += 128u) {
                for (unsigned i = 0u; i < 128u; i++) {
                    buf[i] = (uint8_t)pattern(off + i + which * 65536u);
                }
                if (write(fd, buf, 128u) != 128) {
                    all = 0;
                }
            }
            close(fd);
        }
        if (all) {
            for (unsigned pass = 0u; pass < 3u && all; pass++) {
                fd = open(pass == 1u ? wide_b : wide_a, O_RDONLY);
                for (uint32_t off = 0u; off < 65536u && all; off += 128u) {
                    if (read(fd, buf, 128u) != 128) {
                        all = 0;
                        break;
                    }
                    for (unsigned i = 0u; i < 128u; i++) {
                        uint32_t at = off + i + (pass == 1u ? 65536u : 0u);
                        if ((char)buf[i] != pattern(at)) {
                            all = 0;
                        }
                    }
                }
                close(fd);
            }
        }
        if (all) {
            r += 32u;
        }
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 22u, 0u, 0u);
    }

    /* Lesson 23: errno. A call that fails answers -1 and leaves the
     * reason in errno, a word of the thread's own block (r9 points at
     * it): a file that is not there, a descriptor that is not open, a
     * seek on a pipe, a write to a descriptor open for reading, a
     * directory that exists, an unlink of an open file. A call that
     * succeeds leaves errno alone, and the program may set it itself. A
     * thread's errno is its own: the thread fails with one reason while
     * this thread's errno is another. perror prints the reason. One bit
     * per check, 255 when all pass. */
    if (arg == 23u) {
        uint32_t r = 0u;
        static int pipefd[2];
        static char text[8];
        if (open("/no/such/file", O_RDONLY) == -1 && errno == ENOENT) {
            r += 1u;
        }
        int fd = open_file(g_console);
        (void)fd;
        if (read(7, text, 4u) == -1 && errno == EBADF) {
            r += 2u;
        }
        if (pipe(pipefd) == 0 && lseek(pipefd[0], 0, 0) == -1 && errno == ESPIPE) {
            r += 4u;
        }
        if (write(pipefd[0], "x", 1u) == -1 && errno == EBADF) {
            r += 8u;   /* the read end is open for reading only */
        }
        if (mkdir("/tmp") == -1 && errno == EEXIST) {
            r += 16u;
        }
        int held = open("/tmp/hello", O_RDONLY | O_CREAT);
        if (held >= 0 && unlink("/tmp/hello") == -1 && errno == EBUSY) {
            r += 32u;  /* the file is open: its inode number is in use */
        }
        (void)close(held);
        /* errno is the program's to set; a call that succeeds does not
         * touch it. */
        errno = EPERM;
        fd = open_file(g_console);
        if (errno == EPERM) {
            r += 64u;
        }
        /* A thread of its own: it fails with ENOENT while this thread's
         * errno stays EPERM. */
        g_count = 0u;
        pthread_t t = 0;
        (void)pthread_create(&t, thread_errno, NULL);
        (void)pthread_join(t, NULL);
        if (g_count == (uint32_t)ENOENT && errno == EPERM) {
            r += 128u;
        }
        (void)close(fd);
        (void)close(pipefd[0]);
        (void)close(pipefd[1]);
        (void)unlink("/tmp/hello");
        /* perror writes to descriptor 2, which a program starts without:
         * the console is put there first. */
        (void)dup2(open_file(g_console), 2);
        errno = ENOENT;
        perror("open /no/such/file");
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 23u, 0u, 0u);
    }

    /* Lesson 24: a file's size. A file of three pages is cut to 5000
     * bytes through its descriptor (ftruncate): the size is 5000, the
     * byte before the end is still there, a read at the end finds the
     * file ends there, and a descriptor opened before the cut sees the
     * new size too. A write at the end makes the file longer, and the
     * byte before the cut is as it was. The file is cut by its name
     * (truncate). fsync answers 0 (every write went to the disk as it
     * was made), and a cut through a descriptor open for reading only is
     * refused with EINVAL. One bit per check, 127 when all pass. */
    if (arg == 24u) {
        static const char path[] = "/disk/size24";
        static uint8_t buf[128];
        static struct stat st;
        uint32_t r = 0u;
        int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC);
        for (uint32_t off = 0u; off < 12288u; off += 128u) {
            for (unsigned i = 0u; i < 128u; i++) {
                buf[i] = (uint8_t)pattern(off + i);
            }
            (void)write(fd, buf, 128u);
        }
        close(fd);
        fd = open(path, O_RDWR);
        int other = open(path, O_RDONLY);
        if (ftruncate(fd, 5000) == 0 && stat(path, &st) == 0 && st.st_size == 5000u) {
            r += 1u;
        }
        if (lseek(fd, 4990, 0) == 4990 && read(fd, buf, 16u) == 10 && buf[9] == (uint8_t)pattern(4999u)) {
            r += 2u;   /* the last ten bytes, then the end */
        }
        if (read(fd, buf, 8u) == 0 && lseek(fd, 5000, 0) == 5000 && read(fd, buf, 8u) == 0) {
            r += 4u;   /* a read at the end finds nothing */
        }
        if (lseek(other, 5000, 0) == 5000 && read(other, buf, 8u) == 0 && lseek(other, 0, 2) == 5000) {
            r += 8u;   /* the descriptor opened before the cut knows the new size */
        }
        if (lseek(fd, 0, 2) == 5000 && write(fd, "tail", 4u) == 4 && lseek(fd, 4998, 0) == 4998 &&
            read(fd, buf, 6u) == 6 && buf[1] == (uint8_t)pattern(4999u) && buf[2] == 't' && buf[5] == 'l' &&
            stat(path, &st) == 0 && st.st_size == 5004u) {
            r += 16u;  /* longer again: what was there is as it was, then the new bytes */
        }
        close(other);
        if (truncate(path, 10) == 0 && stat(path, &st) == 0 && st.st_size == 10u &&
            lseek(fd, 0, 0) == 0 && read(fd, buf, 16u) == 10 && buf[0] == (uint8_t)pattern(0u)) {
            r += 32u;
        }
        if (fsync(fd) == 0) {
            int ro = open(path, O_RDONLY);
            if (ftruncate(ro, 0) == -1 && errno == EINVAL && stat(path, &st) == 0 && st.st_size == 10u) {
                r += 64u;  /* a cut through a read-only descriptor changes nothing */
            }
            close(ro);
        }
        close(fd);
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 24u, 0u, 0u);
    }

    /* Lesson 25: a time limit on waiting. select on a pipe's read end
     * that nobody writes gives up after one tick of the kernel (100 ms)
     * with nothing ready, and has taken at least that long; the same
     * call with bytes in the pipe answers at once; the call works again
     * after a time ran out; a write end nobody reads is ready at once (a
     * write to it is answered, with -1), whatever the limit. One bit per
     * check, 15 when all pass. */
    if (arg == 25u) {
        static int pfd[2];
        fd_set readers;
        uint32_t r = 0u;
        (void)pipe(pfd);
        FD_ZERO(&readers);
        FD_SET(pfd[0], &readers);
        uint32_t t0 = hal_user_syscall(K_SYS_TICKS, 0u, 0u, 0u);
        int n = select_timeout(8, &readers, NULL, 1u);
        uint32_t t1 = hal_user_syscall(K_SYS_TICKS, 0u, 0u, 0u);
        if (n == 0 && readers == 0u && t1 - t0 >= 1u) {
            r += 1u;   /* nothing came in one tick: 0, and a tick went by */
        }
        (void)write(pfd[1], "x", 1u);
        FD_ZERO(&readers);
        FD_SET(pfd[0], &readers);
        t0 = hal_user_syscall(K_SYS_TICKS, 0u, 0u, 0u);
        n = select_timeout(8, &readers, NULL, 2u);
        t1 = hal_user_syscall(K_SYS_TICKS, 0u, 0u, 0u);
        if (n == 1 && FD_ISSET(pfd[0], &readers) && t1 == t0) {
            r += 2u;   /* the byte is there: answered now */
        }
        FD_ZERO(&readers);
        FD_SET(pfd[0], &readers);
        if (select_timeout(8, &readers, NULL, 1u) == 1) {
            r += 4u;   /* the byte is still there after the call that counted it */
        }
        (void)close(pfd[0]);
        pfd[0] = -1;
        fd_set writers;
        FD_ZERO(&writers);
        FD_SET(pfd[1], &writers);
        t0 = hal_user_syscall(K_SYS_TICKS, 0u, 0u, 0u);
        n = select_timeout(8, NULL, &writers, 5u);
        t1 = hal_user_syscall(K_SYS_TICKS, 0u, 0u, 0u);
        if (n == 1 && FD_ISSET(pfd[1], &writers) && t1 == t0 && write(pfd[1], "y", 1u) == -1) {
            r += 8u;   /* nobody reads: ready at once, and the write is refused */
        }
        (void)close(pfd[1]);
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 25u, 0u, 0u);
    }

    /* Lesson 26: a detached thread. pthread_detach says nobody will
     * collect the thread: it is reaped as it ends, so its pages go back
     * then and pthread_join never finds it (ECHILD). The thread may
     * detach itself. One bit per check, 62 when all pass. */
    if (arg == 26u) {
        uint32_t r = 0u;
        pthread_t t;
        uint32_t t0 = hal_user_syscall(K_SYS_TICKS, 0u, 0u, 0u);
        if (pthread_create(&t, thread_mark, NULL) == 0 && pthread_detach(t) == 0) {
            while (g_mark26 == 0u && hal_user_syscall(K_SYS_TICKS, 0u, 0u, 0u) - t0 < 20u) {
                sched_yield();
            }
            if (g_mark26 == 1u) {
                r += 2u;   /* it ran and ended */
            }
            errno = 0;
            if (pthread_join(t, NULL) == -1 && errno == ECHILD) {
                r += 4u;   /* nothing left to collect */
            }
        }
        errno = 0;
        if (pthread_detach(getpid()) == -1 && errno == EINVAL) {
            r += 8u;   /* the process itself is not a thread */
        }
        errno = 0;
        if (pthread_detach(7) == -1 && errno == ESRCH) {
            r += 16u;  /* no such thread here */
        }
        if (pthread_create(&t, thread_self_detach, NULL) == 0) {
            while (g_self_detach_rc == -100 && hal_user_syscall(K_SYS_TICKS, 0u, 0u, 0u) - t0 < 40u) {
                sched_yield();
            }
            errno = 0;
            if (g_self_detach_rc == 0 && pthread_join(t, NULL) == -1 && errno == ECHILD) {
                r += 32u;  /* a thread detaches itself, and is gone */
            }
        }
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 26u, 0u, 0u);
    }

    /* Lesson 27: the shell appends, fits names and sets a name. ">>"
     * writes after what the file holds; "cat g/" followed by a star and
     * ".txt" names every file that fits, in the directory's order; a
     * word that fits nothing stays as it is; NAME=value then $NAME. The kernel's side is
     * checked here too: a descriptor opened with O_APPEND writes at the
     * end even when another descriptor made the file longer since, and
     * after a lseek on it. One bit per check, 254 when all pass. */
    if (arg == 27u) {
        static char sh_name[] = "sh";
        static char script[] = "cd /tmp\nmkdir g\necho one > g/a.txt\necho two >> g/a.txt\n"
                               "echo three > g/b.txt\ncat g/*.txt\necho *.nomatch\nX=hi\necho $X-there\nexit\n";
        static char out[256];
        static char buf[32];
        int con = open(g_console, O_WRONLY);
        int in_pipe[2], out_pipe[2];
        pipe(in_pipe);
        pipe(out_pipe);
        pid_t child = fork();
        if (child == 0) {
            dup2(in_pipe[0], 0);
            close(in_pipe[0]);
            close(in_pipe[1]);
            dup2(out_pipe[1], 1);
            close(out_pipe[0]);
            close(out_pipe[1]);
            char *sh_args[2];
            sh_args[0] = sh_name;
            sh_args[1] = NULL;
            execv("/bin/sh", sh_args);
            _exit(127);
        }
        close(in_pipe[0]);
        close(out_pipe[1]);
        for (const char *s = script; *s != '\0';) {
            unsigned n = 0u;
            while (s[n] != '\0' && s[n++] != '\n') {
            }
            (void)write(in_pipe[1], s, n);
            s += n;
        }
        close(in_pipe[1]);
        int status = 1;
        waitpid(child, &status, 0u);
        int total = read(out_pipe[0], out, sizeof(out) - 1u);
        close(out_pipe[0]);
        if (total < 0) {
            total = 0;
        }
        out[total] = '\0';
        uint32_t r = 0u;
        if (status == 0 && find_in(out, total, "one\ntwo\nthree\n") != NULL) {
            r += 2u;   /* ">>" kept the first line, and * named both files in order */
        }
        if (find_in(out, total, "*.nomatch\n") != NULL) {
            r += 4u;   /* a word that fits nothing stays as it is */
        }
        if (find_in(out, total, "hi-there\n") != NULL) {
            r += 8u;   /* NAME=value, then $NAME */
        }
        /* O_APPEND in the kernel: a second description made the file
         * longer after the appending one was opened; the appending one
         * writes after that, and still does after a lseek on it. */
        (void)unlink("/tmp/app27");
        int plain = open("/tmp/app27", O_WRONLY | O_CREAT | O_TRUNC);
        int appending = open("/tmp/app27", O_WRONLY | O_APPEND);
        (void)write(plain, "ab", 2u);
        (void)write(plain, "cd", 2u);
        (void)lseek(appending, 0, 0);
        (void)write(appending, "X", 1u);
        close(plain);
        close(appending);
        int chk = open("/tmp/app27", O_RDONLY);
        int n = read(chk, buf, sizeof(buf));
        close(chk);
        if (n == 5 && buf[0] == 'a' && buf[3] == 'd' && buf[4] == 'X') {
            r += 16u;  /* the file is abcdX */
        }
        (void)unlink("/tmp/g/a.txt");
        (void)unlink("/tmp/g/b.txt");
        (void)rmdir("/tmp/g");
        (void)con;
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 27u, 0u, 0u);
    }

    /* Lesson 28: a symbolic link is an entry whose bytes name another
     * path. Opening, stat-ing or changing to the link goes to what it
     * names: a target without a leading slash is read relative to the
     * directory the link is in. lstat and readlink see the link itself;
     * unlink removes the link and leaves the file. A link that names
     * itself is refused with ELOOP. Only the disk file system has links.
     * One bit per check, 126 when all pass. */
    if (arg == 28u) {
        static char real28[] = "/disk/real28.txt";
        static char buf[64];
        static struct stat st;
        uint32_t r = 0u;
        (void)unlink("/disk/loop28");
        (void)unlink("/disk/link28");
        (void)unlink("/disk/d28/up28");
        (void)rmdir("/disk/d28");
        int fd = open(real28, O_WRONLY | O_CREAT | O_TRUNC);
        (void)write(fd, "twenty-eight", 12u);
        close(fd);
        if (symlink("real28.txt", "/disk/link28") == 0) {
            fd = open("/disk/link28", O_RDONLY);
            int n = fd == -1 ? -1 : read(fd, buf, sizeof(buf));
            if (fd != -1) {
                close(fd);
            }
            if (n == 12 && buf[0] == 't' && buf[11] == 't') {
                r += 2u;   /* the link opens as the file it names */
            }
        }
        if (stat("/disk/link28", &st) == 0 && st.st_mode == S_IFREG && st.st_size == 12u &&
            lstat("/disk/link28", &st) == 0 && st.st_mode == S_IFLNK) {
            r += 4u;   /* stat follows the link, lstat does not */
        }
        errno = 0;
        int n = readlink("/disk/link28", buf, sizeof(buf) - 1u);
        buf[n > 0 ? (unsigned)n : 0u] = '\0';
        if (n == 10 && same(buf, "real28.txt", 10u)) {
            errno = 0;
            if (readlink(real28, buf, sizeof(buf)) == -1 && errno == EINVAL) {
                r += 8u;   /* the target as written; a file is not a link */
            }
        }
        if (mkdir("/disk/d28") == 0 && symlink("../real28.txt", "/disk/d28/up28") == 0) {
            fd = open("/disk/d28/up28", O_RDONLY);
            n = fd == -1 ? -1 : read(fd, buf, sizeof(buf));
            if (fd != -1) {
                close(fd);
            }
            if (n == 12 && buf[6] == '-') {
                r += 16u;  /* a relative target is read from the link's directory */
            }
        }
        if (symlink("/disk/loop28", "/disk/loop28") == 0) {
            errno = 0;
            if (open("/disk/loop28", O_RDONLY) == -1 && errno == ELOOP) {
                r += 32u;  /* a link that names itself ends in ELOOP */
            }
        }
        errno = 0;
        if (symlink("real28.txt", "/disk/link28") == -1 && errno == EEXIST &&
            unlink("/disk/link28") == 0 && lstat("/disk/link28", &st) == -1 &&
            stat(real28, &st) == 0) {
            r += 64u;  /* one name, one entry: the link went, the file stayed */
        }
        (void)unlink("/disk/loop28");
        (void)unlink("/disk/d28/up28");
        (void)rmdir("/disk/d28");
        (void)unlink(real28);
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 28u, 0u, 0u);
    }

    /* Lesson 29: the clock and sleeping. There is one clock, the
     * milliseconds since the board started, and both clocks answer it;
     * gettimeofday and clock_gettime agree. A sleep is at least the
     * request and at most a tick more: the kernel sleeps to the next
     * tick and asks the clock again, so a request shorter than a tick
     * ends at the next one. An unknown clock is EINVAL; a zero request
     * returns at once. One bit per check, 254 when all pass. */
    if (arg == 29u) {
        static struct timeval tv0, tv1;
        static struct timespec ts, req, rem;
        uint32_t r = 0u;
        gettimeofday(&tv0, NULL);
        req.tv_sec = 0;
        req.tv_nsec = 1000000L;   /* 1 ms: the next tick */
        (void)nanosleep(&req, &rem);
        gettimeofday(&tv1, NULL);
        uint32_t us0 = (uint32_t)tv0.tv_sec * 1000000u + (uint32_t)tv0.tv_usec;
        uint32_t us1 = (uint32_t)tv1.tv_sec * 1000000u + (uint32_t)tv1.tv_usec;
        if (us1 > us0 && us1 - us0 < 500000u && rem.tv_sec == 0 && rem.tv_nsec == 0) {
            r += 2u;   /* the clock moved, by less than half a second; nothing is left */
        }
        req.tv_nsec = 250000000L;   /* 250 ms */
        (void)nanosleep(&req, &rem);
        gettimeofday(&tv1, NULL);
        us1 = (uint32_t)tv1.tv_sec * 1000000u + (uint32_t)tv1.tv_usec;
        uint32_t slept = us1 - us0;
        if (slept >= 250000u && slept < 600000u) {
            r += 4u;   /* 1 ms and 250 ms took at least that, under half a second */
        }
        gettimeofday(&tv0, NULL);
        errno = 0;
        if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0 && errno == 0) {
            uint32_t mono_us = (uint32_t)ts.tv_sec * 1000000u + (uint32_t)ts.tv_nsec / 1000u;
            uint32_t day_us = (uint32_t)tv0.tv_sec * 1000000u + (uint32_t)tv0.tv_usec;
            uint32_t diff = mono_us > day_us ? mono_us - day_us : day_us - mono_us;
            if (diff < 5000u) {
                r += 8u;   /* the monotonic clock and the time of day agree */
            }
        }
        errno = 0;
        if (clock_gettime(7u, &ts) == -1 && errno == EINVAL) {
            r += 16u;  /* a clock that is not there */
        }
        gettimeofday(&tv0, NULL);
        req.tv_sec = 0;
        req.tv_nsec = 0;
        if (nanosleep(&req, &rem) == 0) {
            gettimeofday(&tv1, NULL);
            us0 = (uint32_t)tv0.tv_sec * 1000000u + (uint32_t)tv0.tv_usec;
            us1 = (uint32_t)tv1.tv_sec * 1000000u + (uint32_t)tv1.tv_usec;
            if (us1 - us0 < 100000u) {
                r += 32u;  /* nothing asked, nothing waited */
            }
        }
        if (nanosleep(NULL, &rem) == -1 && errno == EFAULT) {
            r += 64u;  /* a null request */
        }
        gettimeofday(&tv0, NULL);
        (void)sleep(1u);
        gettimeofday(&tv1, NULL);
        us0 = (uint32_t)tv0.tv_sec * 1000000u + (uint32_t)tv0.tv_usec;
        us1 = (uint32_t)tv1.tv_sec * 1000000u + (uint32_t)tv1.tv_usec;
        if (us1 - us0 >= 1000000u && us1 - us0 < 2000000u) {
            r += 128u; /* sleep(1) is a second at least */
        }
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 29u, 0u, 0u);
    }

    /* Lesson 30: mounting at run time. A mount point is "/" and one
     * name; mount gives the file system at one mount point a second
     * one, and the two names answer the same files. The target must be
     * free, the source must be mounted, and both must be one name.
     * umount takes the name away, unless a descriptor is open on a
     * file it answered. One bit per check, 383 when all pass. */
    if (arg == 30u) {
        static char buf[16];
        uint32_t r = 0u;
        DIR *root = opendir("/");
        struct dirent *e;
        bool listed = false;
        while (root != NULL && (e = readdir(root)) != NULL) {
            if (same(e->d_name, "mnt", 4u)) {
                listed = true;
            }
        }
        if (root != NULL) {
            closedir(root);
        }
        if (!listed && mount("/tmp", "/mnt") == 0) {
            root = opendir("/");
            listed = false;
            while (root != NULL && (e = readdir(root)) != NULL) {
                if (same(e->d_name, "mnt", 4u)) {
                    listed = true;
                }
            }
            if (root != NULL) {
                closedir(root);
            }
            if (listed) {
                r += 1u;  /* the mount point is in the root's listing now */
            }
        }
        (void)unlink("/tmp/a30");
        int fd = open("/mnt/a30", O_WRONLY | O_CREAT | O_TRUNC);
        int n = fd == -1 ? -1 : (int)write(fd, "shared", 6u);
        if (fd != -1) {
            close(fd);
        }
        fd = open("/tmp/a30", O_RDONLY);
        n = fd == -1 ? -1 : read(fd, buf, sizeof(buf));
        if (fd != -1) {
            close(fd);
        }
        if (n == 6 && same(buf, "shared", 6u)) {
            r += 2u;   /* written through one name, read through the other */
        }
        errno = 0;
        if (mount("/tmp", "/mnt") == -1 && errno == EBUSY) {
            r += 4u;   /* the target is taken */
        }
        errno = 0;
        if (mount("/nosuch", "/x") == -1 && errno == ENOENT) {
            r += 8u;   /* nothing is mounted at the source */
        }
        errno = 0;
        if (mount("/tmp", "/a/b") == -1 && errno == EINVAL) {
            r += 16u;  /* a mount point is one name */
        }
        fd = open("/mnt/a30", O_RDONLY);
        errno = 0;
        if (fd != -1 && umount("/mnt") == -1 && errno == EBUSY) {
            r += 32u;  /* a file of the file system is open */
        }
        if (fd != -1) {
            close(fd);
        }
        errno = 0;
        if (umount("/mnt") == 0 && open("/mnt/a30", O_RDONLY) == -1) {
            r += 64u;  /* the name is gone, and so is the path under it */
        }
        errno = 0;
        if (umount("/mnt") == -1 && errno == ENOENT) {
            r += 256u; /* nothing is mounted there any more */
        }
        (void)unlink("/tmp/a30");
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 30u, 0u, 0u);
    }

    /* Lesson 31: the tools over milestone 28 to 30. The shell makes a
     * symbolic link with "ln -s", refuses a second one at the same
     * name, mounts the RAM file system at /mnt and takes it away
     * again, sleeps a second and runs uptime; ls shows a link with an
     * arrow and the root's listing has the mount point while it is
     * mounted. One bit per check, 766 when all pass. */
    if (arg == 31u) {
        static char sh_name[] = "sh";
        static char script[] = "cd /disk\nln -s /disk/motd l31\nln -s /disk/motd l31\nls l31\ncd /\n"
                               "mount /tmp /mnt\nls /\numount /mnt\nsleep 1\nuptime\nexit\n";
        static char out[512];
        static struct stat st;
        static struct timeval t0, t1;
        int con = open(g_console, O_WRONLY);
        int in_pipe[2], out_pipe[2];
        pipe(in_pipe);
        pipe(out_pipe);
        pid_t child = fork();
        if (child == 0) {
            dup2(in_pipe[0], 0);
            close(in_pipe[0]);
            close(in_pipe[1]);
            dup2(out_pipe[1], 1);
            close(out_pipe[0]);
            close(out_pipe[1]);
            char *sh_args[2];
            sh_args[0] = sh_name;
            sh_args[1] = NULL;
            execv("/bin/sh", sh_args);
            _exit(127);
        }
        close(in_pipe[0]);
        close(out_pipe[1]);
        gettimeofday(&t0, NULL);
        for (const char *s = script; *s != '\0';) {
            unsigned n = 0u;
            while (s[n] != '\0' && s[n++] != '\n') {
            }
            (void)write(in_pipe[1], s, n);
            s += n;
        }
        close(in_pipe[1]);
        /* Everything the shell writes, read as it comes (the pipe holds
         * 64 bytes; the shell would wait on a full one) until its side
         * closes: the shell has exited. */
        int total = 0;
        int k;
        while (total < (int)sizeof(out) - 1 && (k = read(out_pipe[0], out + total, sizeof(out) - 1u - (unsigned)total)) > 0) {
            total += k;
        }
        close(out_pipe[0]);
        int status = 1;
        waitpid(child, &status, 0u);
        gettimeofday(&t1, NULL);
        out[total] = '\0';
        uint32_t r = 0u;
        if (status == 0 && find_in(out, total, "l31 -> /disk/motd\n") != NULL) {
            r += 2u;   /* ln -s made a link, ls shows where it points */
        }
        if (find_in(out, total, "sh: not linked\n") != NULL) {
            r += 4u;   /* the name was taken */
        }
        if (find_in(out, total, "mnt/\n") != NULL) {
            r += 8u;   /* the root's listing has the mount point */
        }
        if (find_in(out, total, "up ") != NULL) {
            r += 16u;  /* uptime ran */
        }
        (void)unlink("/disk/l31");
        if (lstat("/disk/l31", &st) == -1 && stat("/disk/motd", &st) == 0) {
            r += 32u;  /* the link went; the file it named stayed */
        }
        uint32_t us0 = (uint32_t)t0.tv_sec * 1000000u + (uint32_t)t0.tv_usec;
        uint32_t us1 = (uint32_t)t1.tv_sec * 1000000u + (uint32_t)t1.tv_usec;
        if (us1 - us0 >= 1000000u) {
            r += 64u;  /* sleep 1 was a second at least */
        }
        if (us1 - us0 < 3000000u) {
            r += 512u; /* and under three */
        }
        errno = 0;
        if (mount("/tmp", "/mnt") == 0 && umount("/mnt") == 0) {
            r += 128u; /* the shell's umount took the name away */
        }
        (void)con;
        hal_user_syscall(SYS_REPORT, r, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 31u, 0u, 0u);
    }

    /* A path that is not there: the kernel says so with -1. */
    int missing = open_file(g_missing);
    hal_user_syscall(SYS_REPORT, missing == BAD_FD ? 1u : 0u, 0u, 0u);

    int con = open_file(g_console);
    write_file(con, g_greeting);
    g_own = g_own + 1u;
    g_zero = g_own + 1u;
    hal_user_syscall(SYS_REPORT, g_zero, 0u, 0u);
    if (arg == 0u) {
        /* The kernel's text is mapped privileged only: this is a fault. */
        uint32_t stolen = *(volatile uint32_t *)0xc0081000u;
        hal_user_syscall(SYS_REPORT, stolen, 0u, 0u);
    }
    if (arg == 2u) {
        /* exec: this image ends here. The file replaces it, and the
         * descriptor it opened carries over: exec keeps open files.
         * Only a failed exec comes back. */
        int r = exec_file(g_self, 3u);
        hal_user_syscall(SYS_REPORT, r == -1 ? 2u : 0u, 0u, 0u);
        hal_user_syscall(HAL_SYS_EXIT, 9u, 0u, 0u);
    }
    uint32_t pid = hal_user_syscall(K_SYS_FORK, 0u, 0u, 0u);
    if (pid == 0u) {
        /* The child: its own copy of the data, on its own pages. It
         * writes, gives up the CPU, and writes again: the scheduler
         * runs its parent in between, because both are RUNNING. */
        write_file(con, g_child);
        g_own = g_own + 100u;
        hal_user_syscall(SYS_REPORT, g_own, 0u, 0u);
        hal_user_syscall(K_SYS_YIELD, 0u, 0u, 0u);
        write_file(con, g_child_again);
        hal_user_syscall(HAL_SYS_EXIT, 7u, 0u, 0u);
    }
    /* The parent: its copy is unchanged. It writes, yields (the child's
     * turn), writes again, then waits: the child is still RUNNING, so
     * the wait blocks the parent until the child has exited. */
    write_file(con, g_parent_first);
    hal_user_syscall(SYS_REPORT, g_own, 0u, 0u);
    hal_user_syscall(K_SYS_YIELD, 0u, 0u, 0u);
    write_file(con, g_parent_again);
    uint32_t code = hal_user_syscall(K_SYS_WAIT, pid, 0u, 0u);
    write_file(con, g_parent);
    close_file(con);
    hal_user_syscall(HAL_SYS_EXIT, code, 0u, 0u);
    for (;;) {
    }
}
