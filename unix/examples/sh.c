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
 *   >> file       as > file, and the file is not made empty: the
 *                 program writes after what the file holds
 *   &             the job runs in the background: the prompt comes back
 *                 at once, and the shell collects the child at the next
 *                 prompt or before it exits
 *   *             in a word: any run of characters in a name, so the
 *                 word is every name of the directory that fits, in the
 *                 order the directory lists them (? is one character);
 *                 a name starting with '.' only fits a word that starts
 *                 with '.'; a word that fits no name stays as it is
 *
 * A word is cut at blanks and at the operators; quotes keep blanks
 * inside a word ("two  spaces" is one word) and a backslash makes the
 * next character ordinary. A $ followed by a name is replaced by the
 * value of that name in the shell's environment before the line is cut
 * (everywhere, inside quotes too; a name that is not set gives an empty
 * word). The program of a command is the first word: a word with no '/'
 * in it is looked up in every directory of PATH (the environment, with
 * /bin:/disk when it is not set), a relative one in the working
 * directory, which "cd" changes (a command of the shell itself, as
 * "exit" is). A command of the form NAME=value (or export NAME=value)
 * sets a name of the environment, which every program of the shell
 * starts with (execve). An empty line does nothing.
 *
 * The job is a pipeline: one fork per program, each connected to the
 * next through a pipe (pipe, dup2, and every end the child does not use
 * closed, which is what makes the end of the file reach the next
 * program). The shell waits for every program of a job in the
 * foreground; a job in the background is collected later with
 * waitpid(-1, WNOHANG), which never blocks.
 *
 * The commands of the shell itself: exit, cd, mkdir, rmdir, mv (rename)
 * and ln (a second name for a file).
 *
 * A line is at most LINE_MAX bytes, a command at most WORDS_MAX words,
 * a job at most CMDS_MAX programs, the environment at most ENV_MAX
 * strings of ENV_BYTES bytes each (a longer one is cut), and the names
 * a word with * or ? fits at most GLOB_MAX.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define LINE_MAX 128u
#define WORDS_MAX 16u
#define CMDS_MAX 3u
#define ENV_MAX 8u
#define ENV_BYTES 64u
#define DEFAULT_PATH "/bin:/disk"

enum token_kind { T_END, T_WORD, T_LT, T_GT, T_GTGT, T_PIPE, T_AMP };

struct command {
    char *argv[WORDS_MAX];
    char *in;    /* "< file" */
    char *out;   /* "> file" or ">> file" */
    bool append; /* ">> file": the file keeps what it holds */
};

#define GLOB_MAX 16u
#define GLOB_BYTES 1024u
static char glob_pool[GLOB_BYTES];   /* the names a word fits, one after the other */
static unsigned glob_used;           /* bytes of glob_pool taken by the line being parsed */
static char *glob_names[GLOB_MAX];
static unsigned glob_count;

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

/* The shell's environment: ENV_MAX strings "NAME=value" (empty slots
 * hold the empty string), and the array of their addresses, NULL-ended,
 * that every execve of the shell hands over. */
static char envs[ENV_MAX][ENV_BYTES];
static char *envp[ENV_MAX + 1u];

/* Rebuilds envp from envs: the strings that are set, then NULL. */
static void env_rebuild(void)
{
    unsigned n = 0u;
    for (unsigned i = 0u; i < ENV_MAX; i++) {
        if (envs[i][0] != '\0') {
            envp[n++] = envs[i];
        }
    }
    envp[n] = NULL;
}

/* Copies "name=value" into slot i (cut at ENV_BYTES). */
static void env_put(unsigned i, const char *name, const char *value)
{
    unsigned o = 0u;
    for (unsigned j = 0u; name[j] != '\0' && o < ENV_BYTES - 1u; j++) {
        envs[i][o++] = name[j];
    }
    if (o < ENV_BYTES - 1u) {
        envs[i][o++] = '=';
    }
    for (unsigned j = 0u; value[j] != '\0' && o < ENV_BYTES - 1u; j++) {
        envs[i][o++] = value[j];
    }
    envs[i][o] = '\0';
}

/* Whether slot i is set to `name` (the text before its '='). */
static int env_named(unsigned i, const char *name)
{
    if (envs[i][0] == '\0') {
        return 0;
    }
    unsigned j = 0u;
    while (name[j] != '\0' && envs[i][j] == name[j]) {
        j++;
    }
    return name[j] == '\0' && envs[i][j] == '=';
}

/* Sets (or replaces) `name` in the environment; -1 when it is full. */
static int env_set(const char *name, const char *value)
{
    for (unsigned i = 0u; i < ENV_MAX; i++) {
        if (env_named(i, name)) {
            env_put(i, name, value);
            return 0;
        }
    }
    for (unsigned i = 0u; i < ENV_MAX; i++) {
        if (envs[i][0] == '\0') {
            env_put(i, name, value);
            env_rebuild();
            return 0;
        }
    }
    return -1;
}

/* The value of `name` in the environment, NULL when it is not set. */
static const char *env_get(const char *name)
{
    for (unsigned i = 0u; i < ENV_MAX; i++) {
        if (env_named(i, name)) {
            const char *v = envs[i];
            while (*v != '=') {
                v++;
            }
            return v + 1;
        }
    }
    return NULL;
}

/* Whether the character may be part of a name after a $. */
static int name_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

/* Copies `in` to `out` with every $NAME replaced by its value (an empty
 * text when it is not set; a $ followed by no name is a $). Cuts at
 * LINE_MAX - 1 bytes. */
static void expand(const char *in, char *out)
{
    unsigned o = 0u;
    for (unsigned i = 0u; in[i] != '\0' && o < LINE_MAX - 1u; i++) {
        if (in[i] != '$') {
            out[o++] = in[i];
            continue;
        }
        char name[LINE_MAX];
        unsigned n = 0u;
        while (name_char(in[i + 1u + n]) && n < LINE_MAX - 1u) {
            name[n] = in[i + 1u + n];
            n++;
        }
        if (n == 0u) {
            out[o++] = '$';
            continue;
        }
        name[n] = '\0';
        i += n;
        const char *v = env_get(name);
        if (v == NULL) {
            continue;
        }
        for (unsigned j = 0u; v[j] != '\0' && o < LINE_MAX - 1u; j++) {
            out[o++] = v[j];
        }
    }
    out[o] = '\0';
}

/* A word of the form NAME=value (a name, an '=', a value): sets the
 * name and returns 1; returns 0 for any other word. */
static int assign(const char *word)
{
    unsigned n = 0u;
    while (name_char(word[n])) {
        n++;
    }
    if (n == 0u || word[n] != '=') {
        return 0;
    }
    char name[ENV_BYTES];
    if (n >= ENV_BYTES) {
        return 0;
    }
    for (unsigned i = 0u; i < n; i++) {
        name[i] = word[i];
    }
    name[n] = '\0';
    if (env_set(name, word + n + 1u) != 0) {
        say("sh: environment full\n");
    }
    return 1;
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
        if (p[1] == '>') {
            *pp = p + 2;
            return T_GTGT;
        }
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
    c->append = false;
}

/* Whether the name fits the word: '*' any run of characters (none
 * too), '?' one character, anything else itself. */
static int fits(const char *name, const char *pat)
{
    if (*pat == '\0') {
        return *name == '\0';
    }
    if (*pat == '*') {
        for (const char *n = name;; n++) {
            if (fits(n, pat + 1)) {
                return 1;
            }
            if (*n == '\0') {
                return 0;
            }
        }
    }
    if (*name == '\0') {
        return 0;
    }
    if (*pat == '?' || *pat == *name) {
        return fits(name + 1, pat + 1);
    }
    return 0;
}

/* Whether the word has a * or a ? in it. */
static int has_glob(const char *word)
{
    for (unsigned i = 0u; word[i] != '\0'; i++) {
        if (word[i] == '*' || word[i] == '?') {
            return 1;
        }
    }
    return 0;
}

/* The names of the directory part of the word that fit its name part
 * (the directory is the working directory when the word has no '/').
 * The names go into glob_names in the order the directory lists them,
 * and glob_count says how many (at most GLOB_MAX); each is copied into
 * glob_pool at glob_used, which only grows while a line is parsed, so
 * the names of every word of the line are there at once. A name that
 * starts with '.' fits only a word that starts with '.'. A word with
 * a directory gets it in front of every name, so the program receives
 * the path it can open. */
static void glob_expand(const char *word)
{
    glob_count = 0u;
    unsigned cut = 0u;
    for (unsigned i = 0u; word[i] != '\0'; i++) {
        if (word[i] == '/') {
            cut = i + 1u;
        }
    }
    static char dir[LINE_MAX];
    if (cut == 0u) {
        dir[0] = '.';
        dir[1] = '\0';
    } else {
        unsigned i = 0u;
        if (cut == 1u) {
            dir[i++] = '/';
        }
        for (; i < cut - 1u && i < LINE_MAX - 1u; i++) {
            dir[i] = word[i];
        }
        dir[i] = '\0';
    }
    const char *pat = word + cut;
    DIR *d = opendir(dir);
    if (d == NULL) {
        return;
    }
    struct dirent *e;
    while (glob_count < GLOB_MAX && (e = readdir(d)) != NULL) {
        if ((e->d_name[0] == '.') != (pat[0] == '.')) {
            continue;
        }
        if (!fits(e->d_name, pat)) {
            continue;
        }
        unsigned start = glob_used;
        unsigned i = 0u;
        while (i < cut && glob_used < GLOB_BYTES - 1u) {
            glob_pool[glob_used++] = word[i++];
        }
        for (unsigned j = 0u; e->d_name[j] != '\0' && glob_used < GLOB_BYTES - 1u; j++) {
            glob_pool[glob_used++] = e->d_name[j];
        }
        glob_pool[glob_used++] = '\0';
        glob_names[glob_count] = &glob_pool[start];
        glob_count++;
    }
    closedir(d);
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
    glob_used = 0u;
    command_clear(&cmds[0]);
    for (;;) {
        enum token_kind t = next_token(&p, &word);
        if (t == T_END) {
            break;
        }
        if (t == T_WORD) {
            if (argc != 0 && has_glob(word)) {
                /* Not the program (its name is looked up as it is): the
                 * names that fit, or the word when none does. */
                glob_expand(word);
                for (unsigned g = 0u; g < glob_count; g++) {
                    if (argc == (int)WORDS_MAX - 1) {
                        return -1;
                    }
                    cmds[n].argv[argc++] = glob_names[g];
                }
                if (glob_count != 0u) {
                    continue;
                }
            }
            if (argc == (int)WORDS_MAX - 1) {
                return -1;
            }
            cmds[n].argv[argc++] = word;
            continue;
        }
        if (t == T_LT || t == T_GT || t == T_GTGT) {
            char *file;
            if (argc == 0 || next_token(&p, &file) != T_WORD) {
                return -1;
            }
            if (t == T_LT) {
                cmds[n].in = file;
            } else {
                cmds[n].out = file;
                cmds[n].append = t == T_GTGT;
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

/* The program of a command: the word itself when it is a path; else the
 * first directory of PATH (the environment, or /bin:/disk) that holds a
 * file of that name, and /bin when none does (which the child reports).
 * Returns a pointer into path. */
static const char *program_of(const char *word, char *path)
{
    if (has_slash(word)) {
        return word;
    }
    const char *dirs = env_get("PATH");
    if (dirs == NULL) {
        dirs = DEFAULT_PATH;
    }
    struct stat st;
    unsigned d = 0u;
    for (;;) {
        unsigned i = 0u;
        while (dirs[d] != '\0' && dirs[d] != ':' && i < LINE_MAX - 1u) {
            path[i++] = dirs[d++];
        }
        if (i < LINE_MAX - 1u) {
            path[i++] = '/';
        }
        for (unsigned j = 0u; word[j] != '\0' && i < LINE_MAX - 1u; j++) {
            path[i++] = word[j];
        }
        path[i] = '\0';
        if (stat(path, &st) == 0 && st.st_mode == S_IFREG) {
            return path;
        }
        if (dirs[d] == '\0') {
            break;
        }
        d++;   /* the ':' before the next directory */
    }
    /* Not in PATH: the first directory is what the child names. */
    unsigned i = 0u;
    const char *fallback = "/bin/";
    while (fallback[i] != '\0' && i < LINE_MAX - 1u) {
        path[i] = fallback[i];
        i++;
    }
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
                int flags = O_WRONLY | O_CREAT | (cmds[i].append ? O_APPEND : O_TRUNC);
                int fd = open(cmds[i].out, flags);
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
            execve(prog, cmds[i].argv, envp);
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

__attribute__((noreturn)) void user_main(uint32_t argc, uint32_t argv, uint32_t envp_in)
{
    (void)argc;
    (void)argv;
    /* The environment the kernel put on the stack is the shell's own:
     * copied into its table, which is what its children get. */
    environ = (char **)envp_in;
    if (environ != NULL) {
        for (char **e = environ; *e != NULL; e++) {
            (void)assign(*e);
        }
    }
    if (env_get("PATH") == NULL) {
        env_set("PATH", DEFAULT_PATH);
    }
    static char line[LINE_MAX];
    static char expanded[LINE_MAX];
    static struct command cmds[CMDS_MAX];
    pid_t pids[CMDS_MAX];
    for (;;) {
        collect_background();
        say("$ ");
        if (!read_line(line)) {
            break;
        }
        expand(line, expanded);
        int n = 0;
        bool background = false;
        int r = parse(expanded, cmds, &n, &background);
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
        /* A name set before a program is for that job alone in Unix; here
         * it is the shell's, and "export" is a word that may come first. */
        if (n == 1) {
            char **words = first;
            if (words[0] != NULL && word_is(words[0], "export") && words[1] != NULL) {
                words = &words[1];
            }
            if (words[1] == NULL && assign(words[0])) {
                continue;
            }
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
        /* mv and ln are two names for one file, or one name moved: the
         * file system's rename and link. */
        if (n == 1 && first[1] != NULL && first[2] != NULL && word_is(first[0], "mv")) {
            if (rename(first[1], first[2]) != 0) {
                say("sh: not moved\n");
            }
            continue;
        }
        if (n == 1 && first[1] != NULL && first[2] != NULL && word_is(first[0], "ln")) {
            /* ln -s target name makes a symbolic link; ln a b a second
             * name for a file. */
            bool symbolic = word_is(first[1], "-s") && first[3] != NULL;
            const char *a = symbolic ? first[2] : first[1];
            const char *b = symbolic ? first[3] : first[2];
            int rc = symbolic ? symlink(a, b) : link(a, b);
            if (rc != 0) {
                say("sh: not linked\n");
            }
            continue;
        }
        /* mount, umount and sleep are the kernel's: the shell waits. */
        if (n == 1 && first[1] != NULL && first[2] != NULL && word_is(first[0], "mount")) {
            if (mount(first[1], first[2]) != 0) {
                say("sh: not mounted\n");
            }
            continue;
        }
        if (n == 1 && first[1] != NULL && word_is(first[0], "umount")) {
            if (umount(first[1]) != 0) {
                say("sh: not unmounted\n");
            }
            continue;
        }
        if (n == 1 && first[1] != NULL && word_is(first[0], "sleep")) {
            /* A number of seconds, in decimal. */
            unsigned secs = 0u;
            for (const char *p = first[1]; *p >= '0' && *p <= '9'; p++) {
                secs = secs * 10u + (unsigned)(*p - '0');
            }
            struct timespec req;
            req.tv_sec = (time_t)secs;
            req.tv_nsec = 0;
            (void)nanosleep(&req, NULL);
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
