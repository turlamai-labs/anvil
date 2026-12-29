/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ji Ren
 *
 * sh: a small shell, with what a shell is for. It reads lines from
 * descriptor 0 (the console, or a pipe: it does not know), cuts each
 * line into words and operators, and runs the line as a job:
 *
 *   a | b | c     three programs, the output of each the input of the next
 *   < file        the program reads the file instead of descriptor 0
 *   > file        the program writes the file instead of descriptor 1
 *                 (made when it is not there, made empty when it is)
 *   &             the job runs in the background: the prompt comes back
 *                 at once, and the shell collects the child at the next
 *                 prompt or before it exits
 *
 * A word is cut at blanks and at the operators; quotes keep blanks
 * inside a word ("two  spaces" is one word) and a backslash makes the
 * next character ordinary. The program of a command is the first word:
 * a word with no '/' in it is looked up in /bin, a relative one in the
 * working directory, which "cd" changes (a command of the shell itself,
 * as "exit" is). An empty line does nothing.
 *
 * The job is a pipeline: one fork per program, each connected to the
 * next through a pipe (pipe, dup2, and every end the child does not use
 * closed, which is what makes the end of the file reach the next
 * program). The shell waits for every program of a job in the
 * foreground; a job in the background is collected later with
 * waitpid(-1, WNOHANG), which never blocks.
 *
 * A line is at most LINE_MAX bytes, a command at most WORDS_MAX words,
 * a job at most CMDS_MAX programs.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#define LINE_MAX 128u
#define WORDS_MAX 16u
#define CMDS_MAX 3u

enum token_kind { T_END, T_WORD, T_LT, T_GT, T_PIPE, T_AMP };

struct command {
    char *argv[WORDS_MAX];
    char *in;    /* "< file" */
    char *out;   /* "> file" */
};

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

/* Whether the word is exactly `text` (a word of the shell itself). */
static int word_is(const char *word, const char *text)
{
    unsigned i = 0u;
    while (word[i] != '\0' && word[i] == text[i]) {
        i++;
    }
    return word[i] == text[i];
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

/* The next word or operator of the line, from *pp. A word is compacted
 * in place (the quotes and the backslashes go, so it only gets shorter)
 * and *word is its start. */
static enum token_kind next_token(char **pp, char **word)
{
    char *p = *pp;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    *pp = p;
    if (*p == '\0') {
        return T_END;
    }
    if (*p == '<') {
        *pp = p + 1;
        return T_LT;
    }
    if (*p == '>') {
        *pp = p + 1;
        return T_GT;
    }
    if (*p == '|') {
        *pp = p + 1;
        return T_PIPE;
    }
    if (*p == '&') {
        *pp = p + 1;
        return T_AMP;
    }
    char *start = p;
    char *o = p;
    for (;;) {
        if (*p == '\0' || *p == ' ' || *p == '\t' || *p == '<' || *p == '>' || *p == '|' || *p == '&') {
            break;
        }
        if (*p == '"' || *p == '\'') {
            char q = *p++;
            while (*p != '\0' && *p != q) {
                if (*p == '\\' && p[1] != '\0' && p[1] == q) {
                    p++;
                }
                *o++ = *p++;
            }
            if (*p != '\0') {
                p++;   /* the closing quote */
            }
        } else if (*p == '\\' && p[1] != '\0') {
            p++;
            *o++ = *p++;
        } else {
            *o++ = *p++;
        }
    }
    *pp = p;
    /* The terminator goes where the word ends. When nothing was taken out
     * of the word, that is the separator itself, which the next token
     * starts at: past it, so it is not read as the end of the line. */
    char sep = *p;
    *o = '\0';
    if (o == p && (sep == ' ' || sep == '\t')) {
        p++;
    }
    *pp = p;
    *word = start;
    return T_WORD;
}

static void command_clear(struct command *c)
{
    c->argv[0] = NULL;
    c->in = NULL;
    c->out = NULL;
}

/* Cuts the line into a job: the programs, their files and whether it is
 * in the background. Returns 0 for an empty line, -1 for a line that is
 * not a job (an operator with nothing around it), 1 otherwise. */
static int parse(char *line, struct command cmds[], int *ncmds, bool *background)
{
    char *p = line;
    char *word = line;
    int n = 0;
    int argc = 0;
    *background = false;
    command_clear(&cmds[0]);
    for (;;) {
        enum token_kind t = next_token(&p, &word);
        if (t == T_END) {
            break;
        }
        if (t == T_WORD) {
            if (argc == (int)WORDS_MAX - 1) {
                return -1;
            }
            cmds[n].argv[argc++] = word;
            continue;
        }
        if (t == T_LT || t == T_GT) {
            char *file;
            if (argc == 0 || next_token(&p, &file) != T_WORD) {
                return -1;
            }
            if (t == T_LT) {
                cmds[n].in = file;
            } else {
                cmds[n].out = file;
            }
            continue;
        }
        /* An operator ends the program list of this command. */
        if (argc == 0) {
            return -1;   /* "|" or "&" with no program before it */
        }
        cmds[n].argv[argc] = NULL;
        argc = 0;
        if (t == T_PIPE) {
            if (n == (int)CMDS_MAX - 1) {
                return -1;
            }
            n++;
            command_clear(&cmds[n]);
            continue;
        }
        /* "&": the end of the line, and the job in the background. */
        *background = true;
        char *rest;
        if (next_token(&p, &rest) != T_END) {
            return -1;
        }
        *ncmds = n + 1;
        return 1;
    }
    if (argc == 0) {
        if (n != 0 || cmds[0].in != NULL || cmds[0].out != NULL) {
            return -1;
        }
        return 0;   /* an empty line */
    }
    cmds[n].argv[argc] = NULL;
    *ncmds = n + 1;
    return 1;
}

/* The program of a command: the word itself when it is a path, else a
 * name under /bin. Returns a pointer into path. */
static const char *program_of(const char *word, char *path)
{
    if (has_slash(word)) {
        return word;
    }
    unsigned i = 0u;
    path[i++] = '/';
    path[i++] = 'b';
    path[i++] = 'i';
    path[i++] = 'n';
    path[i++] = '/';
    for (unsigned j = 0u; word[j] != '\0' && i < LINE_MAX - 1u; j++) {
        path[i++] = word[j];
    }
    path[i] = '\0';
    return path;
}

/* Runs the job: one child per program, a pipe between neighbours, the
 * files of each command in place of descriptor 0 or 1. The ids of the
 * children go into pids. */
static void run(struct command cmds[], int n, pid_t pids[])
{
    static char path[LINE_MAX];
    int prev_read = -1;   /* the read end of the pipe before this command */
    for (int i = 0; i < n; i++) {
        int fds[2] = {-1, -1};
        if (i < n - 1 && pipe(fds) != 0) {
            say("sh: no pipe left\n");
            break;
        }
        pid_t pid = fork();
        if (pid == -1) {
            say("sh: no process left\n");
            if (fds[0] != -1) {
                close(fds[0]);
                close(fds[1]);
            }
            break;
        }
        if (pid == 0) {
            /* The child: the ends it uses go onto 0 and 1, the others
             * close, so the pipe's end of the file is seen by the next
             * program and not held open by this one. */
            if (prev_read != -1) {
                dup2(prev_read, 0);
                close(prev_read);
            }
            if (fds[1] != -1) {
                dup2(fds[1], 1);
                close(fds[1]);
            }
            if (fds[0] != -1) {
                close(fds[0]);
            }
            if (cmds[i].in != NULL) {
                int fd = open(cmds[i].in, O_RDONLY);
                if (fd == -1) {
                    say("sh: cannot read ");
                    say(cmds[i].in);
                    say("\n");
                    _exit(127);
                }
                dup2(fd, 0);
                close(fd);
            }
            if (cmds[i].out != NULL) {
                int fd = open(cmds[i].out, O_WRONLY | O_CREAT | O_TRUNC);
                if (fd == -1) {
                    say("sh: cannot write ");
                    say(cmds[i].out);
                    say("\n");
                    _exit(127);
                }
                dup2(fd, 1);
                close(fd);
            }
            const char *prog = program_of(cmds[i].argv[0], path);
            execv(prog, cmds[i].argv);
            say("sh: ");
            say(prog);
            say(" not found\n");
            _exit(127);
        }
        pids[i] = pid;
        /* The shell's own ends: it reads and writes nothing in the job. */
        if (prev_read != -1) {
            close(prev_read);
        }
        if (fds[1] != -1) {
            close(fds[1]);
        }
        prev_read = fds[0];
    }
    if (prev_read != -1) {
        close(prev_read);
    }
}

/* Collects the children of the background that have ended; never
 * blocks (WNOHANG), so a prompt costs no waiting. */
static void collect_background(void)
{
    int status = 0;
    while (waitpid(-1, &status, WNOHANG) > 0) {
    }
}

__attribute__((noreturn)) void user_main(uint32_t argc, uint32_t argv)
{
    (void)argc;
    (void)argv;
    static char line[LINE_MAX];
    static struct command cmds[CMDS_MAX];
    pid_t pids[CMDS_MAX];
    for (;;) {
        collect_background();
        say("$ ");
        if (!read_line(line)) {
            break;
        }
        int n = 0;
        bool background = false;
        int r = parse(line, cmds, &n, &background);
        if (r == 0) {
            continue;
        }
        if (r < 0) {
            say("sh: not a command\n");
            continue;
        }
        char **first = cmds[0].argv;
        if (first[1] == NULL && len(first[0]) == 4u && first[0][0] == 'e' && first[0][1] == 'x' &&
            first[0][2] == 'i' && first[0][3] == 't') {
            break;
        }
        if (n == 1 && len(first[0]) == 2u && first[0][0] == 'c' && first[0][1] == 'd') {
            const char *dir = (first[1] != NULL) ? first[1] : "/";
            if (chdir(dir) != 0) {
                say("sh: no directory ");
                say(dir);
                say("\n");
            }
            continue;
        }
        /* mkdir and rmdir are the file system's, not programs: the shell
         * makes the call itself. */
        if (n == 1 && first[1] != NULL && word_is(first[0], "mkdir")) {
            if (mkdir(first[1]) != 0) {
                say("sh: no directory made\n");
            }
            continue;
        }
        if (n == 1 && first[1] != NULL && word_is(first[0], "rmdir")) {
            if (rmdir(first[1]) != 0) {
                say("sh: directory not removed\n");
            }
            continue;
        }
        run(cmds, n, pids);
        if (!background) {
            for (int i = 0; i < n; i++) {
                int status = 0;
                waitpid(pids[i], &status, 0u);
            }
        }
    }
    /* A child of the background is still the shell's child: collected
     * here, so the shell leaves no zombie behind. */
    int status = 0;
    while (waitpid(-1, &status, 0u) > 0) {
    }
    _exit(0);
}
