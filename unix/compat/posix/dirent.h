/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * Directories (dirent.h): opendir, readdir, closedir. A directory is
 * read like a file in Bellows: the file layer answers one read with
 * the next name, NUL-terminated, and 0 at the end (k_file.h), which is
 * the way the first Unix systems listed a directory. This layer puts
 * the POSIX shape on it: a DIR is the descriptor, a readdir fills a
 * dirent and returns it, or NULL at the end.
 *
 * A dirent holds the name alone. A directory entry's kind is not
 * stored with it here: ask stat (sys/stat.h) for the path, as a
 * program that wants the kind would do anyway.
 *
 * The DIR records are static and live in this header, so a program
 * made of one source file (every program in Bellows is) has one set
 * of them.
 */

#pragma once

#include <stdbool.h>

#include <fcntl.h>
#include <unistd.h>

#include <sys/stat.h>

#define NAME_MAX 15u

/* How many directories a program may have open at once. */
#define DIRS_MAX 2u

struct dirent {
    char d_name[NAME_MAX + 1u];
};

typedef struct {
    bool used;
    int fd;
    struct dirent entry;
} DIR;

/* Opens the directory at `path` (relative to the working directory).
 * NULL when the path is not a directory, cannot be opened, or the
 * program already has DIRS_MAX directories open. */
static inline DIR *opendir(const char *path)
{
    static DIR dirs[DIRS_MAX];
    unsigned i = 0u;
    while (i < DIRS_MAX && dirs[i].used) {
        i++;
    }
    if (i == DIRS_MAX) {
        return NULL;
    }
    struct stat st;
    int fd = open(path, O_RDONLY);
    if (fd < 0 || stat(path, &st) != 0 || st.st_mode != S_IFDIR) {
        if (fd >= 0) {
            close(fd);
        }
        return NULL;
    }
    dirs[i].used = true;
    dirs[i].fd = fd;
    return &dirs[i];
}

/* The next entry, or NULL at the end of the directory (and after an
 * error: a readdir that fails ends the listing). */
static inline struct dirent *readdir(DIR *dir)
{
    if (dir == NULL || !dir->used) {
        return NULL;
    }
    int n = read(dir->fd, dir->entry.d_name, sizeof(dir->entry.d_name));
    if (n <= 0) {
        return NULL;
    }
    dir->entry.d_name[NAME_MAX] = '\0';
    return &dir->entry;
}

/* Closes the directory. Returns 0, or -1 for a DIR already closed. */
static inline int closedir(DIR *dir)
{
    if (dir == NULL || !dir->used) {
        return -1;
    }
    close(dir->fd);
    dir->used = false;
    return 0;
}
