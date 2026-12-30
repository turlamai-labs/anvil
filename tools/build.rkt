#lang racket/base
;; SPDX-License-Identifier: MIT
;; Copyright (c) 2026 Ji Ren
;;
;; anvil build tool. One Racket program replaces make, cmake and every
;; shell script: it drives the Arm cross-compiler, links each profile and runs
;; the QEMU smoke tests.
;;
;;   racket tools/build.rkt build <rtos|unix>
;;   racket tools/build.rkt run   <rtos|unix>      (interactive, Ctrl-A X to quit QEMU)
;;   racket tools/build.rkt test                   (check layering, build both, boot both under QEMU)
;;   racket tools/build.rkt check                  (include layering only)
;;   racket tools/build.rkt clean
;;   racket tools/build.rkt dist <rtos|unix> [--version X]   (a source bundle of one track)

(require racket/cmdline
         racket/file
         (only-in file/sha1 sha1)
         (only-in file/zip zip)
         racket/format
         racket/list
         racket/path
         racket/port
         racket/string
         racket/system
         (only-in racket/set set set-member?))

;; ---------------------------------------------------------------- repo layout

(define tools-dir (path-only (simplify-path (find-system-path 'run-file))))
(define repo-root (simplify-path (build-path tools-dir 'up)))
(define build-dir (build-path repo-root "build"))

;; A profile's qemu-expect lines are matched in the order the kernel
;; prints them (expect-in-order #t), or each one wherever it comes
;; (#f: the lines of tasks that interleave, listed by subsystem).
(struct profile (name machine cpu march-flags linker-script sources user-programs
                 qemu-expect expect-in-order)
  #:transparent)

(define common-cflags
  '("-std=c2x" "-O2" "-g3" "-Wall" "-Wextra" "-Werror" "-ffreestanding" "-fno-common"
    "-ffunction-sections" "-fdata-sections" "-fno-unwind-tables"
    "-fno-asynchronous-unwind-tables"))

(define asm-cflags '("-g3" "-Wall"))

(define rtos-profile
  (profile "rtos" "netduinoplus2" "cortex-m4"
           '("-mthumb" "-mfloat-abi=hard" "-mfpu=fpv4-sp-d16")
           "rtos/boards/stm32f4/stm32f4.ld"
           '("hal/arm-m/startup.S" "hal/arm-m/arm-m.c" "hal/arm-m/port.S"
             "hal/bus.c" "hal/console.c" "hal/panic.c" "hal/power.c" "lib/string.c"
             "rtos/kernel/k_sched.c" "rtos/kernel/k_task.c"
             "rtos/kernel/k_wait.c" "rtos/kernel/k_sem.c" "rtos/kernel/k_mutex.c"
             "rtos/kernel/k_queue.c" "rtos/kernel/k_event.c" "rtos/kernel/k_pool.c"
             "rtos/kernel/k_timer.c"
             "rtos/examples/main.c"
             "rtos/examples/demo_sched.c" "rtos/examples/demo_isr.c" "rtos/examples/demo_mutex.c"
             "rtos/examples/demo_queue.c" "rtos/examples/demo_event.c" "rtos/examples/demo_pool.c"
             "rtos/examples/demo_tickless.c" "rtos/examples/demo_timer.c"
             "rtos/examples/demo_freertos.c" "rtos/examples/demo_autosar.c"
             "rtos/compat/freertos/FreeRTOS.c" "rtos/compat/freertos/task.c" "rtos/compat/freertos/queue.c"
             "rtos/compat/freertos/semphr.c" "rtos/compat/freertos/event_groups.c"
             "rtos/compat/autosar/os_start.c" "rtos/compat/autosar/os_tasks.c" "rtos/compat/autosar/os_events.c"
             "rtos/compat/autosar/os_resources.c" "rtos/compat/autosar/os_alarms.c"
             "rtos/compat/autosar/os_spinlocks.c" "rtos/compat/autosar/os_interrupts.c"
             "rtos/boards/stm32f4/board.c")
           '()
           '("[fast  ] tick=" "[slow  ] iteration" "[worker] 50M iterations"
             "[isr   ] semaphore from IRQ6, 0"
             "[mutex ] low holds" "[mutex ] low releases at prio=1" "[mutex ] high holds"
             "[queue ] got 10, queued=0" "[queue ] receive timed out"
             "[event ] link+frame flags=0x5" "[event ] frame-or-error flags=0x8"
             "[event ] wait timed out, flags=0x0"
             "[pool  ] allocated 4, free=0" "[pool  ] got block after wait, free=0"
             "[pool  ] freed 4, free=4"
             "[tickless] k_sleep(300): the whole sleep passed with the tick stopped"
             "[tickless] timed wait(200): the whole wait passed with the tick stopped"
             "[timer  ] periodic 1" "[timer  ] periodic 2"
             "[timer  ] one-shot fired in task \"timer\""
             "[timer  ] periodic 3" "[timer  ] periodic stopped from its own callback"
             "[timer  ] all callbacks ran, the idle task slept through them"
             "[freertos] received 42 from queue" "[freertos] event bits=0x3"
             "[freertos] mutex taken"
             "[autosar ] init in mode 1" "[autosar ] cyclic 3"
             "[autosar ] event 0x2 from ISR" "[autosar ] event 0x1 from cyclic task"
             "[autosar ] resource released" "[autosar ] spinlock released")
           #f))

(define unix-profile
  (profile "unix" "virt" "cortex-a7"
           '("-marm")
           "unix/boards/virt/virt.ld"
           '("hal/arm-a/startup.S" "hal/arm-a/arm-a.c"
             "hal/arm-a/gicv2.c" "hal/arm-a/gtimer.c" "hal/power.c" "hal/arm-a/mmu.c"
             "hal/bus.c" "hal/console.c" "hal/panic.c" "lib/string.c"
             "unix/kernel/k_thread.c" "unix/kernel/k_elf.c" "unix/kernel/k_proc.c"
             "unix/kernel/k_dev.c" "unix/kernel/k_console.c" "unix/kernel/k_vfs.c"
             "unix/kernel/k_file.c" "unix/kernel/k_user.c" "unix/kernel/k_romfs.c"
             "unix/kernel/k_page.c" "unix/kernel/k_ramfs.c" "unix/kernel/k_pipe.c"
             "unix/kernel/k_blk.c" "unix/kernel/k_virtio_blk.c" "unix/kernel/k_diskfs.c"
             "unix/kernel/k_cache.c" "unix/kernel/k_errno.c"
             "hal/arm-a/context.c" "hal/arm-a/context.S"
             "unix/examples/main.c"
             "unix/boards/virt/board.c")
           ;; User programs: each is linked as an executable ELF of its
           ;; own with the given script; all of them are packed into a
           ;; ROM file system image the kernel mounts at /bin
           ;; (see build-user-program and build-romfs).
           '(("unix/examples/user_hello.c" . "unix/boards/virt/user.ld")
             ("unix/examples/sh.c" . "unix/boards/virt/user.ld")
             ("unix/examples/echo.c" . "unix/boards/virt/user.ld")
             ("unix/examples/cat.c" . "unix/boards/virt/user.ld")
             ("unix/examples/ls.c" . "unix/boards/virt/user.ld")
             ("unix/examples/env.c" . "unix/boards/virt/user.ld")
             ("unix/examples/uptime.c" . "unix/boards/virt/user.ld"))
           '("=== anvil / unix profile ==="
             "mmu    : on, 131 sections"
             "[unix  ] fs: " "bytes at /bin, console at /dev/console, ram at /tmp"
             "[unix  ] blk: virtio-blk at /dev/vblk, 2048 sectors of 512 bytes (1024 KiB)"
             "[unix  ] disk: bellows fs at /disk, 2048 blocks, 32 inodes"
             "[unix  ] 10 ticks = 1 s" "[unix  ] SGI 0 pended from thread mode"
             "[unix  ] SGI 0 handled" "[unix  ] uptime 3 s"
             "[unix  ] mmu on: 131 sections"
             "[unix  ] threads: 4 created, starting"
             "[unix  ] thread ping: round 1 (ping)"
             "[unix  ] proc 1 (user_hello): /bin/user_hello, "
             "[unix  ] user reports 1"
             "hello from user mode"
             "[unix  ] user reports 4662"
             "user fault: data abort: pc=" "far=0xc0081000 section permission fault"
             "[unix  ] proc 1 (user_hello) stopped by the kernel with code 0"
             "[unix  ] proc 1 reaped"
             "[unix  ] kmain: process 1 gone (fault), back at tick "
             "[unix  ] proc 1 (user_hello): /bin/user_hello, "
             "[unix  ] user reports 4662"
             "[unix  ] proc 1 forked: proc 2"
             "[unix  ] proc 1 (user_hello): copy on write at 0x20f000"
             "hello from the parent"
             "[unix  ] user reports 4661"
             "hello from the child"
             "[unix  ] proc 2 (user_hello): copy on write at 0x1"
             "[unix  ] user reports 4761"
             "hello from the parent again"
             "hello from the child again"
             "[unix  ] proc 2 (user_hello) exited with code 7"
             "[unix  ] proc 2 reaped"
             "hello again from the parent"
             "[unix  ] proc 1 (user_hello) exited with code 7"
             "[unix  ] proc 1 reaped"
             "[unix  ] kmain: process 1 gone with code 7"
             "[unix  ] proc 1 (user_hello): /bin/user_hello, "
             "[unix  ] proc 1 (user_hello): exec "
             " bytes from /bin/user_hello"
             "hello from the exec'd image"
             "[unix  ] user reports 4242"
             "[unix  ] proc 1 (user_hello) exited with code 5"
             "[unix  ] kmain: process 1 gone with code 5"
             "[unix  ] proc 1 (user_hello): /bin/user_hello, "
             "[unix  ] proc 1 (user_hello) preempted at tick "
             "[unix  ] user reports 4444"
             "[unix  ] proc 1 (user_hello) exited with code 5"
             "[unix  ] kmain: process 1 gone with code 5"
             "[unix  ] proc 1 (user_hello): /bin/user_hello, "
             "dir /bin:"
             "  user_hello"
             "  etc"
             "dir /dev:"
             "  console"
             "motd: hello from a file"
             "[unix  ] user reports 18"
             "[unix  ] proc 1 (user_hello) exited with code 6"
             "[unix  ] kmain: process 1 gone with code 6"
             "[unix  ] proc 1 (user_hello): /bin/user_hello, "
             "tmp: written to /tmp"
             "[unix  ] user reports 1611"
             "[unix  ] proc 1 (user_hello) exited with code 7"
             "[unix  ] kmain: process 1 gone with code 7"
             "[unix  ] proc 1 (user_hello): /bin/user_hello, "
             "posix: dup, pipe, mmap, pthread"
             "pipe: ping"
             "[unix  ] proc 1 (user_hello): thread 2 at 0x"
             "[unix  ] proc 1 (user_hello): thread 3 at 0x"
             "[unix  ] proc 2 (user_hello) exited with code 0"
             "[unix  ] proc 2 reaped"
             "[unix  ] proc 3 (user_hello) exited with code 0"
             "[unix  ] proc 3 reaped"
             "thread: 2"
             "[unix  ] user reports 425140"
             "[unix  ] proc 1 (user_hello) exited with code 8"
             "[unix  ] proc 1 reaped"
             "[unix  ] kmain: process 1 gone with code 8"
             "[unix  ] proc 1 (user_hello): /bin/user_hello, "
             "[unix  ] proc 1 forked: proc 2"
             "[unix  ] proc 1: pipe read waits"
             "[unix  ] proc 2 (user_hello) exited with code 3"
             "pipe: ping after a wait"
             "[unix  ] proc 2 reaped"
             "[unix  ] user reports 3411"
             "[unix  ] proc 1 (user_hello) exited with code 3"
             "[unix  ] kmain: process 1 gone with code 3"
             "one two"
             "sh: /bin/nothing not found"
             "[unix  ] proc 2 (sh) exited with code 0"
             "shell: done"
             "[unix  ] user reports 20"
             "[unix  ] kmain: process 1 gone with code 9"
             "[unix  ] user reports 191117"
             "[unix  ] kmain: process 1 gone with code 10"
             "[signal] SIGALRM handler ran over the loop"
             "[signal] SIGUSR1 handler ran as raise returned"
             "killed by signal 15"
             "gone with code 143"
             "chdir /tmp/d12"
             "[dirs] made, entered, cleaned and removed"
             "user reports 4095"
             "gone with code 12"
             "[shell] cd, a file, a pipeline and a background job"
             "user reports 63"
             "gone with code 13"
             "[stat] a file, a directory, a device, a listing, a heap"
             "user reports 1023"
             "gone with code 14"
             "[disk] a block device: seek, a partial sector, two descriptors"
             "user reports 1023"
             "gone with code 15"
             "dir /disk/d1:"
             "  f.txt"
             "[diskfs] a file system on the disk: files that outlive the board"
             "user reports 8191"
             "gone with code 16"
             "user reports 3"
             "[unix  ] proc 1 (echo): exec 4508 bytes from /disk/echo with 2 arguments"
             "from the disk"
             "user reports 21"
             "[unix  ] proc 1 (env): exec"
             "HOME=/disk"
             "LESSON=18"
             "user reports 1023"
             "gone with code 19"
             "maps 2 pages of mapped20"
             "page 1 of the file"
             "unmapped mapped20, 0 pages written back"
             "user reports 255"
             "gone with code 20"
             "futex wake at "
             "user reports 31"
             "gone with code 21"
             "user reports 63"
             "gone with code 22"
             "open /no/such/file: no such file or directory"
             "user reports 255"
             "gone with code 23"
             "user reports 127"
             "gone with code 24"
             "user reports 15"
             "gone with code 25"
             "user reports 62"
             "gone with code 26"
             "user reports 30"
             "gone with code 27"
             "user reports 126"
             "gone with code 28"
             "user reports 254"
             "gone with code 29"
             "user reports 383"
             "gone with code 30"
             "user reports 766"
             "gone with code 31"
             "[unix  ] thread pong: round 2 (pong)"
             "[unix  ] thread zoom: round 3 (zoom)"
             "[unix  ] threads: all exited, back in kmain"
             "[unix  ] idle: 45 sleeps, 45 ticks with the tick stopped"
             "[unix  ] cache: ")
           #t))

(define profiles (hash "rtos" rtos-profile "unix" unix-profile))

;; ------------------------------------------------------------ tool discovery

(define windows? (eq? (system-path-convention-type) 'windows))

(define (exe-name s) (if windows? (string-append s ".exe") s))

(define (winget-packages-dir)
  (define local (getenv "LOCALAPPDATA"))
  (if local (build-path local "Microsoft" "WinGet" "Packages") #f))

;; Places the Windows installers (winget, Arm, QEMU) put their binaries.
(define (windows-search-dirs)
  (define sys (getenv "SystemDrive"))
  (define drive (if sys sys "C:"))
  (filter values
          (list (winget-packages-dir)
                (build-path drive "Program Files" "qemu")
                (build-path drive "Program Files (x86)" "Arm GNU Toolchain arm-none-eabi"))))

(define (find-exec name)
  (define wanted (exe-name name))
  (or (find-executable-path name)
      ;; for/or returns the first non-#f body result; for/first would stop at
      ;; the first directory even when it holds no match.
      (for*/or ([base (in-list (windows-search-dirs))]
                #:when (directory-exists? base))
        (for/or ([p (in-directory base
                                (lambda (dir)
                                  (<= (length (explode-path dir))
                                      (+ (length (explode-path base)) 3))))]
                 #:when (and (file-exists? p)
                             (string=? (path->string (file-name-from-path p)) wanted)))
          (path->complete-path p)))))

(define gcc-path (make-parameter #f))
(define qemu-path (make-parameter #f))

(define (gcc) (or (gcc-path) (find-exec "arm-none-eabi-gcc")
                 (error 'build "arm-none-eabi-gcc not found on PATH or under winget; use --toolchain-bin")))
(define (qemu) (or (qemu-path) (find-exec "qemu-system-arm")
                   (error 'build "qemu-system-arm not found on PATH or under winget; use --qemu-bin")))

;; ------------------------------------------------------------- subprocess glue

(define (run/exit what args)
  (printf "  ~a ~a\n" (file-name-from-path what) (string-join (map ~a args) " "))
  ;; stdout becomes a pipe (#f), stderr is merged into it ('stdout); the pipe
  ;; is pumped to the console so diagnostics appear in order even when the
  ;; caller's console redirects output.
  (define-values (p out _i _e) (apply subprocess #f #f 'stdout what args))
  (define pump (thread (lambda () (copy-port out (current-output-port)))))
  (subprocess-wait p)
  (thread-wait pump)
  (subprocess-status p))

(define (run what args)
  (define code (run/exit what args))
  (unless (zero? code)
    (eprintf "FAILED (exit ~a): ~a\n" code what)
    (exit code)))

;; ------------------------------------------------------------- layering rules
;; A directory may include only what the layers beneath it provide, so a
;; reader can trust the layout: the kernel never sees a register, a board
;; never reaches into another board, and the kernel-private wait list never
;; escapes. The two tracks, rtos/ and unix/, share hal/, lib/ and tools/
;; only: nothing under one track includes anything under the other, which
;; the allowed lists below make impossible without a rule of their own.
;; `check` enforces all of it and `test` runs it before compiling.

;; Freestanding standard headers, without the angle brackets.
(define std-headers
  (set "stdbool.h" "stddef.h" "stdint.h" "inttypes.h" "stdarg.h"))

(define (relative-string p)
  (string-replace (path->string (find-relative-path repo-root p)) "\\" "/"))

;; Include prefixes each directory is allowed to use.
(define (allowed-prefixes rel)
  (define (under prefix) (string-prefix? rel prefix))
  (cond
    [(under "rtos/kernel/") (list "rtos/kernel/" "hal/hal.h" "lib/")]
    [(under "rtos/compat/freertos/")
     (list "rtos/compat/freertos/" "rtos/kernel/" "hal/hal.h" "lib/")]
    [(under "rtos/compat/") (list "rtos/compat/" "rtos/kernel/" "hal/hal.h" "lib/")]
    [(under "rtos/boards/") (list "rtos/boards/" "hal/" "lib/")]
    [(under "rtos/examples/") (list "rtos/" "hal/" "lib/")]
    ;; The unix kernel owns the MMU's user half (process tables), so it
    ;; sees hal/mmu.h; the RTOS kernel has no MMU and never does.
    [(under "unix/kernel/") (list "unix/kernel/" "hal/hal.h" "hal/mmu.h" "lib/")]
    ;; The POSIX layer is user code: it wraps the user-mode entry (hal/user.h)
    ;; and the kernel's call numbers, and includes itself by its POSIX names.
    [(under "unix/compat/") (list "unix/compat/" "unix/kernel/" "hal/" "lib/")]
    [(under "unix/boards/") (list "unix/boards/" "hal/" "lib/")]
    [(under "unix/examples/") (list "unix/" "hal/" "lib/")]
    [(under "hal/") (list "hal/" "lib/")]
    [(under "lib/") (list "lib/")]
    [else (list)]))

;; Directories that must not contain inline assembly or raw register access.
(define (no-asm? rel)
  (ormap (lambda (prefix) (string-prefix? rel prefix))
         '("rtos/kernel/" "unix/kernel/" "rtos/boards/" "unix/boards/"
           "rtos/examples/" "unix/examples/" "lib/")))

(define skip-dirs '(".git" "build" "docs"))

;; Every .c/.h file under `dir`, depth first, skipping build output, git
;; data and documentation. Written by hand so the walk is obvious.
(define (source-files dir)
  (define (walk d)
    (define entries (directory-list d))
    (define files
      (for/list ([e (in-list entries)]
                 #:when (and (file-exists? (build-path d e))
                             (regexp-match? #rx"[.](c|h)$" (path->string e))))
        (build-path d e)))
    (define sub-files
      (for/list ([e (in-list entries)]
                 #:when (and (directory-exists? (build-path d e))
                             (not (member (path->string e) skip-dirs))))
        (walk (build-path d e))))
    (apply append files sub-files))
  (walk dir))

(define (file-violations p)
  (define rel (relative-string p))
  (define allowed (allowed-prefixes rel))
  (define out '())
  (for ([line (in-list (file->lines p))] [n (in-naturals 1)])
    (define inc (regexp-match #px"^\\s*#\\s*include\\s*<([^>]+)>" line))
    (define bad?
      (cond
        [(and (no-asm? rel) (regexp-match? #px"\\b(__asm__|asm)\\s*\\(" line)) #t]
        [inc
         (define h (cadr inc))
         (not (or (set-member? std-headers h)
                  (and (string=? h "rtos/kernel/k_wait.h")
                       (string-prefix? rel "rtos/kernel/"))
                  ;; A POSIX header of the layer (<unistd.h>, <pthread.h>,
                  ;; <sys/mman.h>): a program or the layer itself includes it
                  ;; by its POSIX name, which says nothing of where it is.
                  (and (or (string-prefix? rel "unix/compat/posix/")
                           (string-prefix? rel "unix/examples/"))
                       (file-exists? (build-path repo-root "unix/compat/posix" h)))
                  (ormap (lambda (pre) (string-prefix? h pre)) allowed)))]
        [else #f]))
    (when bad?
      (set! out (cons (format "~a:~a: ~a" rel n (string-trim line)) out))))
  (reverse out))

(define (layering-violations)
  (map file-violations (source-files repo-root)))

(define (check-layering)
  (define violations (flatten (layering-violations)))
  (if (null? violations)
      (printf "layering: OK\n")
      (begin
        (for ([v (in-list violations)])
          (eprintf "~a\n" v))
        (exit 1))))

;; ------------------------------------------------------------------- building

(define (source-flags p src)
  (define march (profile-march-flags p))
  (define cpu (list (string-append "-mcpu=" (profile-cpu p))))
  (if (string-suffix? src ".S")
      (append asm-cflags cpu march)
      (append common-cflags cpu march
              (list "-I" (path->string repo-root)))))

;; A user program is an executable ELF of its own: compiled like the kernel
;; (freestanding, the same CPU) and linked with its own script at the
;; virtual addresses it runs at. The kernel cannot read a disk yet, so the
;; programs are packed into one ROM file system image (see build-romfs)
;; that is linked into the kernel as a C byte array.
;; Returns (cons name bytes): the file name under /bin and the ELF.
(define (build-user-program p out src script)
  (define stem (path->string (file-name-from-path (path-replace-extension src ""))))
  (define obj (build-path out (string-append stem ".user.o")))
  (define elf (build-path out (string-append stem ".elf")))
  (run (gcc) (append (source-flags p src)
                     ;; r9 is the thread's own block (errno): the program
                     ;; never uses the register for anything else.
                     (list "-ffixed-r9"
                           "-I" (path->string (build-path repo-root "unix/compat/posix"))
                           "-c" (path->string (build-path repo-root src))
                           "-o" (path->string obj))))
  (run (gcc)
       (append (list (path->string obj)
                     (string-append "-mcpu=" (profile-cpu p)))
               (profile-march-flags p)
               (list "-T" (path->string (build-path repo-root script))
                     "-nostdlib" "-nostartfiles" "-static" "-Wl,--gc-sections"
                     "-Wl,--build-id=none" "-Wl,--no-warn-rwx-segments"
                     ;; The program is compiled with -g3 like everything
                     ;; else; the file the kernel mounts needs no debug
                     ;; info or symbol table.
                     "-Wl,-s"
                     "-o" (path->string elf))))
  (cons stem (file->bytes elf)))

;; The ROM file system image (the format is in unix/kernel/k_romfs.h):
;; "K" and a kind byte ('R' file, 'D' directory), the NUL-terminated name
;; length and the data size as a header, then the name and the data, each
;; padded to 4; a zero header ends every stream. A directory's data is a
;; stream of its own. A name with a "/" in it puts the file in a directory
;; of the same name (one level, which is what the lesson needs). Written
;; as one C array, g_romfs, that the kernel mounts at /bin.
(define (build-romfs out files)
  (define (pad4 n) (* 4 (ceiling (/ n 4))))
  (define end (make-bytes 8 0))
  (define (stream records)
    (apply bytes-append (append records (list end))))
  (define (record kind name data)
    (define nb (string->bytes/utf-8 (string-append name "\0")))
    (define size (bytes-length data))
    (define total (+ 8 (pad4 (bytes-length nb)) (pad4 size)))
    (define rec (make-bytes total 0))
    (bytes-copy! rec 0 (bytes (char->integer #\K) (bytes-ref kind 0)))
    (define nl (bytes-length nb))
    (bytes-set! rec 2 (bitwise-and nl #xff))
    (bytes-set! rec 3 (arithmetic-shift nl -8))
    (bytes-copy! rec 4 (integer->integer-bytes size 4 #f))
    (bytes-copy! rec 8 nb)
    (bytes-copy! rec (+ 8 (pad4 (bytes-length nb))) data)
    rec)
  ;; A file named "dir/name" lives in the directory "dir"; a name without
  ;; "/" is at the top. One level is what the lesson needs.
  (define (parts f) (string-split (car f) "/"))
  (define (in-dir? d f)
    (and (= 2 (length (parts f))) (string=? d (car (parts f)))))
  (define (file-record f) (record #"R" (last (parts f)) (cdr f)))
  (define top
    (for/list ([f (in-list files)] #:unless (= 2 (length (parts f))))
      (file-record f)))
  (define dir-names
    (remove-duplicates
     (for/list ([f (in-list files)] #:when (= 2 (length (parts f))))
       (car (parts f)))))
  (define dirs
    (for/list ([d (in-list dir-names)])
      (record #"D" d (stream (map file-record (filter (lambda (f) (in-dir? d f)) files))))))
  (define image (stream (append top dirs)))
  (define blob (build-path out "romfs_blob.c"))
  (with-output-to-file blob
    #:exists 'replace
    (lambda ()
      (printf "// Generated by tools/build.rkt: the ROM file system image as bytes.\n")
      (printf "#include <stdint.h>\n\n")
      (printf "const uint8_t g_romfs[] = {\n")
      (let loop ([i 0])
        (when (< i (bytes-length image))
          (printf "    ")
          (for ([j (in-range (min 16 (- (bytes-length image) i)))])
            (printf "0x~a," (~r (bytes-ref image (+ i j)) #:base 16 #:min-width 2 #:pad-string "0")))
          (printf "\n")
          (loop (+ i 16))))
      (printf "};\n")
      (printf "const unsigned g_romfs_size = sizeof(g_romfs);\n")))
  (relative-string blob))

;; The unix profile's disk under QEMU: a raw image of 2048 sectors of 512
;; bytes, which QEMU shows the kernel as a virtio-blk device (qemu-args,
;; -drive and -device virtio-blk-device). The image is a Bellows disk file
;; system (the format is in unix/kernel/k_diskfs.h), made here by mkfs:
;; a superblock in sector 0, the block bitmap in sector 1, 32 inodes of 32
;; bytes in sectors 2 and 3, data from sector 4. It holds "/motd" and
;; "/etc/version", which the lesson reads back; what the lesson writes
;; stays in the image until the next build, and disk-image-has? lets the
;; test look at what the kernel wrote. The image is written under the
;; build directory as disk.img every time.
(define disk-sectors 2048)
;; The inode table starts in this block and holds 32 inodes of 32 bytes
;; in two blocks; the superblock (below) says so too.
(define disk-itable-block 2)

(define (bytes-u32-ref b off)
  (for/sum ([i (in-range 4)])
    (arithmetic-shift (bytes-ref b (+ off i)) (* 8 i))))

(define (bytes-u32-set! b off v)
  (for ([i (in-range 4)])
    (bytes-set! b (+ off i) (bitwise-and #xff (arithmetic-shift v (* -8 i))))))

(define (bitmap-set! b i)
  (bytes-set! b (quotient i 8)
              (bitwise-ior (bytes-ref b (quotient i 8)) (arithmetic-shift 1 (remainder i 8)))))

(define (build-disk out)
  (define image (make-bytes (* 512 disk-sectors) 0))
  (define bitmap (make-bytes 512 0))
  (define next-block 4)
  (define next-inode 1)                   ; the root takes inode 1
  ;; The next free data block, marked used in the bitmap.
  (define (alloc!)
    (define b next-block)
    (set! next-block (+ next-block 1))
    (bitmap-set! bitmap b)
    b)
  ;; An inode of 32 bytes: type (1 directory, 2 file), links, size, five
  ;; direct blocks and one indirect block; its offset in the image.
  (define (make-inode! type size)
    (define ino next-inode)
    (set! next-inode (+ next-inode 1))
    (define off (+ (* 512 disk-itable-block) (* 32 ino)))
    (bytes-set! image off type)
    (bytes-set! image (+ off 2) 1)             ; links
    (bytes-u32-set! image (+ off 4) size)
    (values ino off))
  ;; A directory of one block: entries of a 16-byte name and an inode
  ;; number, 25 to a block; inode 0 is a free entry.
  (define (make-dir!)
    (define-values (ino off) (make-inode! 1 512))
    (define block (alloc!))
    (bytes-u32-set! image (+ off 8) block)
    (values ino block))
  (define (dir-add! block name ino)
    (define added #f)
    (for ([slot (in-range 25)] #:unless added)
      (define off (+ (* 512 block) (* slot 20)))
      (when (zero? (bytes-u32-ref image (+ off 16)))
        (bytes-copy! image off (string->bytes/utf-8 (string-append name "\0")))
        (bytes-u32-set! image (+ off 16) ino)
        (set! added #t)))
    (unless added (error 'build "directory block full")))
  (define (make-file! data)
    (define-values (ino off) (make-inode! 2 (bytes-length data)))
    (define block (alloc!))
    (bytes-u32-set! image (+ off 8) block)
    (bytes-copy! image (* 512 block) data)
    ino)
  ;; The superblock.
  (bytes-copy! image 0 (string->bytes/utf-8 "BELLOWS-FS1\0\0"))
  (bytes-u32-set! image 12 1)                       ; version
  (bytes-u32-set! image 16 disk-sectors)
  (bytes-u32-set! image 20 32)                      ; inodes
  (bytes-u32-set! image 24 4)                       ; first data block
  (bytes-u32-set! image 28 1)                       ; the root inode
  (bytes-u32-set! image 32 1)                       ; the block bitmap's block
  (bytes-u32-set! image 36 2)                       ; the inode table's first block
  (bytes-u32-set! image 40 2)                       ; blocks in the inode table
  (for ([b (in-range 4)]) (bitmap-set! bitmap b))
  ;; The contents: /motd and /etc/version.
  (define-values (root root-block) (make-dir!))
  (dir-add! root-block "motd" (make-file! #"hello from the disk\n"))
  (define-values (etc etc-block) (make-dir!))
  (dir-add! root-block "etc" etc)
  (dir-add! etc-block "version" (make-file! #"disk image 1\n"))
  (bytes-copy! image 512 bitmap)
  (define img (build-path out "disk.img"))
  (with-output-to-file img
    #:exists 'replace
    (lambda () (write-bytes image)))
  img)

;; Whether the disk image under `out` holds a directory entry of that
;; name (16 bytes, NUL-padded) with a non-zero inode after it: the test's
;; proof that what the kernel wrote reached the disk.
(define (disk-image-has? out name)
  (define image (with-input-from-file (build-path out "disk.img") port->bytes))
  (define needle (string->bytes/utf-8 (string-append name "\0")))
  (for/or ([off (in-range 0 (- (bytes-length image) 20))])
    (and (equal? (subbytes image off (+ off (bytes-length needle))) needle)
         (positive? (bytes-u32-ref image (+ off 16))))))

(define (build-profile p)
  (define out (build-path build-dir (profile-name p)))
  (make-directory* out)
  ;; User programs first: the kernel compiles against their file system.
  (define programs
    (for/list ([prog (in-list (profile-user-programs p))])
      (build-user-program p out (car prog) (cdr prog))))
  ;; The lesson's directory: /bin/etc/motd, a file below a directory,
  ;; which the program lists and reads (unix/examples/user_hello.c, arg 5).
  (define lesson-files (list (cons "etc/motd" #"hello from a file\n")))
  (define romfs (if (null? programs)
                    '()
                    (list (build-romfs out (append programs lesson-files)))))
  (unless (null? programs)
    (build-disk out))
  (define objs
    (for/list ([src (in-list (append (profile-sources p) romfs))])
      (define obj (build-path out (string-append (path->string (file-name-from-path src)) ".o")))
      (run (gcc) (append (source-flags p src)
                         (list "-c" (path->string (build-path repo-root src))
                               "-o" (path->string obj))))
      obj))
  (define elf (build-path out (string-append (profile-name p) ".elf")))
  (define map-file (build-path out (string-append (profile-name p) ".map")))
  (run (gcc)
       (append (map path->string objs)
               ;; The same -m flags as for compilation, so that gcc selects
               ;; the matching libgcc multilib (hard-float on Cortex-M4).
               (profile-march-flags p) (list (string-append "-mcpu=" (profile-cpu p)))
               (list "-T" (path->string (build-path repo-root (profile-linker-script p)))
                     "-nostdlib" "-nostartfiles" "-Wl,--gc-sections"
                     (string-append "-Wl,-Map=" (path->string map-file))
                     "-lgcc" "-o" (path->string elf))))
  elf)

;; --------------------------------------------------------------- QEMU sessions

(define (qemu-args p elf)
  ;; The unix profile's disk image (build-disk), as a virtio-blk device. The
  ;; virt machine's virtio-mmio transports answer the legacy interface by
  ;; default; the driver speaks the modern one (virtio 1.x), so they are
  ;; told not to. Writes go through to the host file before the guest's
  ;; write completes, so disk-image-has? sees them after QEMU is killed.
  (define disk (build-path build-dir (profile-name p) "disk.img"))
  (append (list "-M" (profile-machine p)
                "-cpu" (profile-cpu p)
                "-kernel" (path->string elf)
                "-nographic" "-no-reboot")
          (if (file-exists? disk)
              (list "-global" "virtio-mmio.force-legacy=false"
                    "-drive" (string-append "file=" (path->string disk)
                                            ",if=none,format=raw,cache=writethrough,id=hd0")
                    "-device" "virtio-blk-device,drive=hd0")
              '())))

(define (qemu-run p elf)
  (run/exit (qemu) (qemu-args p elf)))

;; Boots the ELF under QEMU, streams output, and succeeds once every expected
;; Boots the ELF under QEMU, streams output, and succeeds once every expected
;; line has been seen. In order (profile expect-in-order): each line of
;; output takes off every expected line it holds, from the front of the
;; list, and a report line that repeats an earlier lesson's value is not a
;; pass of the later lesson. Out of order: each line wherever it comes
;; (tasks that interleave). Fails on timeout.
(define (qemu-expect p elf [timeout-sec 30])
  (define args (qemu-args p elf))
  (define-values (proc out _in _err)
    (apply subprocess #f #f #f (qemu) args))
  (define lines (make-channel))
  (thread (lambda ()
            (let loop ()
              (define l (read-line out 'any))
              (unless (eof-object? l)
                (channel-put lines l)
                (loop)))))
  (define deadline (+ (current-inexact-milliseconds) (* 1000 timeout-sec)))
  (define (take-front l remaining)
    (if (and (pair? remaining) (string-contains? l (car remaining)))
        (take-front l (cdr remaining))
        remaining))
  (define ok?
    (let loop ([remaining (profile-qemu-expect p)])
      (cond
        [(null? remaining) #t]
        [(> (current-inexact-milliseconds) deadline) #f]
        [else
         (define l (sync/timeout 0.5 lines))
         (cond
           [(not l) (loop remaining)]
           [else
            (displayln l)
            (loop (if (profile-expect-in-order p)
                      (take-front l remaining)
                      (filter (lambda (e) (not (string-contains? l e))) remaining)))])])))
  (subprocess-kill proc #t)
  (subprocess-wait proc)
  ok?)

(define (test-all)
  (check-layering)
  (define results
    (for/list ([name (in-list '("rtos" "unix"))])
      (define p (hash-ref profiles name))
      (printf "== ~a: build ==\n" name)
      (define elf (build-profile p))
      (printf "== ~a: boot under QEMU (~a) ==\n" name (profile-machine p))
      (define ok? (qemu-expect p elf))
      ;; What the lesson wrote to the disk must be in the image, not only
      ;; in the kernel's memory (unix only; the rtos profile has no disk).
      (define disk-ok? (or (null? (profile-user-programs p))
                           (and (disk-image-has? (build-path build-dir name) "d1")
                                (disk-image-has? (build-path build-dir name) "f.txt")
                                (disk-image-has? (build-path build-dir name) "echo"))))
      (printf "== ~a: ~a ==\n\n" name (if (and ok? disk-ok?) "PASS" "FAIL"))
      (cons name (and ok? disk-ok?))))
  (for ([r results])
    (printf "~a: ~a\n" (car r) (if (cdr r) "PASS" "FAIL")))
  (unless (andmap cdr results)
    (exit 1)))

;; -------------------------------------------------------------------- command

(define (clean)
  (when (directory-exists? build-dir)
    (delete-directory/files build-dir)))

;; ----------------------------------------------------------------------- dist
;; A source bundle of one track: what a project that uses that system
;; needs and nothing of the other. Tracked files only (git ls-files), so
;; build output never ships; a manifest with the SHA-1 of every file rides
;; along, and a fixed timestamp keeps the archive byte-for-byte repeatable
;; for the same commit.
;;
;;   racket tools/build.rkt dist rtos --version 0.1.0
;;   -> build/dist/anvil-0.1.0.zip, containing anvil-0.1.0/
;;      with <track>/, hal/, lib/, tools/, docs/common.scrbl, docs/hal.scrbl,
;;      LICENSE and MANIFEST.sha1. (dist unix -> bellows-0.1.0.zip)

;; product name of each track, as it appears in the archive name
(define dist-names '#hash((rtos . "anvil") (unix . "bellows")))

(define dist-shared '("hal/" "lib/" "tools/" "docs/common.scrbl" "docs/hal.scrbl" "LICENSE"))

(define (dist-file? track f)
  (or (string-prefix? f (string-append track "/"))
      (ormap (lambda (p) (if (string-suffix? p "/")
                             (string-prefix? f p)
                             (string=? f p)))
             dist-shared)))

(define (git-ls-files)
  (string-split (with-output-to-string (lambda () (system "git ls-files"))) "\n"))

(define (dist-files track)
  (sort (filter (lambda (f) (and (non-empty-string? f) (dist-file? track f)))
                (git-ls-files))
        string<?))

(define (dist-track p version)
  (define track (profile-name p))
  (define name (format "~a-~a" (hash-ref dist-names (string->symbol track)) version))
  (define dist-dir (build-path build-dir "dist"))
  (define stage (build-path dist-dir name))
  (define files (dist-files track))
  (when (null? files)
    (error 'dist "no tracked files found; run from a git checkout"))
  (when (directory-exists? stage) (delete-directory/files stage))
  (make-directory* stage)
  (define manifest
    (for/list ([f (in-list files)])
      (define src (build-path repo-root f))
      (define dst (build-path stage f))
      (make-directory* (path-only dst))
      (copy-file src dst)
      (format "~a  ~a" (sha1 (file->bytes src)) f)))
  (with-output-to-file (build-path stage "MANIFEST.sha1")
    #:exists 'truncate/replace
    (lambda ()
      (printf "# ~a: ~a files, sha1 of each\n" name (length files))
      (for ([line (in-list manifest)]) (displayln line))))
  (define archive (build-path dist-dir (string-append name ".zip")))
  (when (file-exists? archive) (delete-file archive))
  (parameterize ([current-directory dist-dir])
    (zip archive #:timestamp 315532800 name))
  (delete-directory/files stage)
  (printf "~a: ~a files, ~a bytes\n"
          (relative-string archive)
          (+ 1 (length files))
          (file-size archive))
  (void))

(module+ main
  (define prof-name #f)
  (define dist-version "dev")
  ;; racket's command-line stops reading options after the first positional
  ;; argument, so a flag that follows the profile is picked out by hand
  (define (take-flag! args flag)
    (cond [(or (null? args) (null? (cdr args))) args]
          [(string=? (car args) flag)
           (set! dist-version (cadr args))
           (take-flag! (cddr args) flag)]
          [else (cons (car args) (take-flag! (cdr args) flag))]))
  (define action
    (command-line
     #:program "build"
     #:once-each
     [("--toolchain-bin") dir "directory containing arm-none-eabi-gcc"
                          (gcc-path (build-path dir (exe-name "arm-none-eabi-gcc")))]
     [("--qemu-bin") dir "directory containing qemu-system-arm"
                     (qemu-path (build-path dir (exe-name "qemu-system-arm")))]
     #:args (action . rest)
     (begin
       (define positional (take-flag! rest "--version"))
       (when (pair? positional)
         (set! prof-name (car positional)))
       (string->symbol action))))
  (define (profile-arg who)
    (hash-ref profiles (or prof-name (error who "profile required"))))
  (case action
    [(build) (build-profile (profile-arg 'build)) (void)]
    [(run) (define p (profile-arg 'run))
           (qemu-run p (build-profile p))]
    [(test) (test-all)]
    [(check) (check-layering)]
    [(dist) (dist-track (profile-arg 'dist) dist-version)]
    [(clean) (clean)]
    [else (error 'build "unknown action ~a" action)]))
