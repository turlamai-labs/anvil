/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * ls: lists a directory, one entry per line: the name with "/" after a
 * directory, the name and the size after a file, the name alone after
 * a device. The directory is the argument, or the working directory.
 * The names come one read at a time from the directory's descriptor
 * (dirent.h); what each name is comes from stat on the path made of
 * the directory and the name (sys/stat.h), the way a Unix ls asks the
 * file system for each entry too.
 */

#include <stddef.h>
#include <stdint.h>

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

static unsigned len(const char *s)
{
    unsigned n = 0u;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static void say(const char *s)
{
    (void)write(1, s, len(s));
}

/* Writes n as decimal. */
static void say_number(unsigned n)
{
    char digits[10];
    unsigned i = 0u;
    do {
        digits[i++] = (char)('0' + n % 10u);
        n /= 10u;
    } while (n != 0u);
    while (i > 0u) {
        (void)write(1, &digits[--i], 1u);
    }
}

__attribute__((noreturn)) void user_main(uint32_t argc, uint32_t argv)
{
    char **args = (char **)argv;
    const char *dir_path = argc > 1u ? args[1] : ".";
    static char path[64];
    struct stat st0;
    /* An entry that is not a directory (a file, a link, a device) is
     * listed as itself: the name after the last slash, the size after a
     * file, the target after a link. */
    if (lstat(dir_path, &st0) == 0 && st0.st_mode != S_IFDIR) {
        static char target[64];
        const char *slash = dir_path;
        const char *name = dir_path;
        while (*slash != '\0') {
            if (*slash == '/') {
                name = slash + 1;
            }
            slash++;
        }
        say(name);
        if (st0.st_mode == S_IFLNK) {
            int t = readlink(dir_path, target, sizeof(target));
            if (t < 0) {
                t = 0;
            }
            say(" -> ");
            (void)write(1, target, (unsigned)t);
        } else if (st0.st_mode == S_IFREG) {
            say(" ");
            say_number((unsigned)st0.st_size);
        }
        say("\n");
        _exit(0);
    }
    DIR *dir = opendir(dir_path);
    if (dir == NULL) {
        say("ls: not a directory: ");
        say(dir_path);
        say("\n");
        _exit(1);
    }
    unsigned base = len(dir_path);

    if (base > sizeof(path) - 1u - NAME_MAX - 1u) {
        base = sizeof(path) - 1u - NAME_MAX - 1u;
    }
    for (unsigned i = 0u; i < base; i++) {
        path[i] = dir_path[i];
    }
    unsigned cut = base;
    if (base == 0u || dir_path[base - 1u] != '/') {
        path[cut++] = '/';
    }
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        const char *name = entry->d_name;
        unsigned n = len(name);
        if (n > NAME_MAX) {
            n = NAME_MAX;
        }
        for (unsigned i = 0u; i < n; i++) {
            path[cut + i] = name[i];
        }
        path[cut + n] = '\0';
        struct stat st;
        if (lstat(path, &st) != 0) {
            continue;   /* went between the listing and the stat: not shown */
        }
        (void)write(1, name, n);
        if (st.st_mode == S_IFLNK) {
            /* The link itself: its target follows the arrow. */
            static char target[64];
            int t = readlink(path, target, sizeof(target));
            if (t < 0) {
                t = 0;
            }
            say(" -> ");
            (void)write(1, target, (unsigned)t);
        } else if (st.st_mode == S_IFDIR) {
            say("/");
        } else if (st.st_mode == S_IFREG) {
            say(" ");
            say_number((unsigned)st.st_size);
        }
        say("\n");
    }
    closedir(dir);
    _exit(0);
}
