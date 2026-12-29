/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * sh: a shell, and only just one. It reads lines from descriptor 0
 * (the console, or a pipe: it does not know), cuts each line into words,
 * forks, and in the child execs the first word with the words as the
 * arguments. A word with no '/' in it is looked up in /bin. The parent
 * waits for the child, then prints the prompt again. The words "exit"
 * end the shell, and an empty line does nothing.
 *
 * Not here: quotes, redirection, "|" (the lesson builds the pipe
 * around the shell instead), variables, "cd", a path with several
 * directories (docs/HISTORY.md). A line is at most 64 bytes and a
 * command at most 8 words.
 *
 * The arguments of the programs it runs are what this program was given
 * as a process: fork, then execv in the child, with the array of words
 * the line was cut into.
 */

#include <stddef.h>
#include <stdint.h>

#include <unistd.h>

#define LINE_MAX 64u
#define WORDS_MAX 8u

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

static int has_slash(const char *s)
{
    for (unsigned i = 0u; s[i] != '\0'; i++) {
        if (s[i] == '/') {
            return 1;
        }
    }
    return 0;
}

/* One line from descriptor 0, without the newline; 0 at the end of the
 * file (the pipe's write end closed), which ends the shell. */
static int read_line(char *line)
{
    unsigned n = 0u;
    for (;;) {
        char c;
        int got = read(0, &c, 1u);   /* blocks until a byte or the end */
        if (got <= 0) {
            line[n] = '\0';
            return n != 0u;
        }
        if (c == '\n') {
            break;
        }
        if (n < LINE_MAX - 1u) {
            line[n++] = c;
        }
    }
    line[n] = '\0';
    return 1;
}

/* Cuts the line into words at runs of blanks; the array ends with NULL
 * and holds the count in *argc. */
static void cut(char *line, char *argv[], int *argc)
{
    int n = 0;
    char *p = line;
    while (*p != '\0' && n < (int)WORDS_MAX - 1) {
        while (*p == ' ') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        argv[n++] = p;
        while (*p != '\0' && *p != ' ') {
            p++;
        }
        if (*p == ' ') {
            *p++ = '\0';
        }
    }
    argv[n] = NULL;
    *argc = n;
}

__attribute__((noreturn)) void user_main(uint32_t argc, uint32_t argv)
{
    (void)argc;
    (void)argv;
    static char line[LINE_MAX];
    static char path[LINE_MAX];
    char *args[WORDS_MAX];
    int nargs;
    for (;;) {
        say("$ ");
        if (!read_line(line)) {
            _exit(0);
        }
        cut(line, args, &nargs);
        if (nargs == 0) {
            continue;
        }
        if (args[1] == NULL && len(args[0]) == 4u && args[0][0] == 'e' && args[0][1] == 'x' &&
            args[0][2] == 'i' && args[0][3] == 't') {
            _exit(0);
        }
        /* The program: the word itself when it is a path, else /bin. */
        const char *file = args[0];
        if (!has_slash(file)) {
            unsigned i = 0u;
            path[i++] = '/';
            path[i++] = 'b';
            path[i++] = 'i';
            path[i++] = 'n';
            path[i++] = '/';
            for (unsigned j = 0u; file[j] != '\0' && i < LINE_MAX - 1u; j++) {
                path[i++] = file[j];
            }
            path[i] = '\0';
            file = path;
        }
        pid_t pid = fork();
        if (pid == 0) {
            execv(file, args);
            /* Only a failed exec comes back: the file is not there. */
            say("sh: ");
            say(file);
            say(" not found\n");
            _exit(127);
        }
        int status = 0;
        waitpid(pid, &status);
    }
}
