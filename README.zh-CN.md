# Anvil

**[English](README.md)** · 简体中文

两个面向 Arm 开发板的操作系统，来自同一棵源码树、共用一套硬件抽象层，目标是
真实硬件，不只是拿来读：

- **Anvil**（`rtos/`）：面向 Cortex-M4 微控制器的固定优先级抢占式 RTOS，也能以
  FreeRTOS 和 AUTOSAR OS 的名字调用。
- **Bellows**（`unix/`）：面向 Cortex-A7 应用处理器的 Unix 风格内核：用户态、页表、
  进程、文件、管道、shell。

两者是两个独立的系统，只共用 HAL、freestanding 库和构建工具。选一个目录待在里面
就够了：每条线都有自己的内核、兼容层、课例、板级文件和手册。仓库用的是第一个
系统的名字：单说「Anvil」指 RTOS，「Anvil 和 Bellows」指两者。

**状态：Anvil 里程碑 M6 完成，Bellows 里程碑 M31 完成。** 两条线均以
`-std=c2x -Wall -Wextra -Werror` 编译并在 QEMU 下启动。尚未在任何开发板上验证；
首批目标是 STM32F4（Anvil）和 i.MX6ULL（Bellows）。

## 第一次启动

依赖：Racket、Arm GNU Toolchain（`arm-none-eabi-gcc`）、`qemu-system-arm`。

```
racket tools/build.rkt build rtos      # 或 build unix
racket tools/build.rkt run   rtos       # 或 run   unix
racket tools/build.rkt test            # 两条线一起跑，CI 也是这样
```

`tools/build.rkt` 是唯一的构建入口。它在 `PATH` 或 Windows 安装器默认位置查找
工具链，然后编译、链接、启动 QEMU，并检查每条线是否输出了预期内容。

然后打开你想学的那条线的手册：

| 线 | 手册 | 阅读方式 |
|---|---|---|
| Anvil | `rtos/docs/manual.scrbl` | `raco scribble --html rtos/docs/manual.scrbl` |
| Bellows | `unix/docs/manual.scrbl` | `raco scribble --html unix/docs/manual.scrbl` |

两本手册的开头是同一章（`docs/common.scrbl`）：怎么构建、什么是内核、什么是操作
系统，以及这条线的阅读顺序。

## 两个系统，一套 HAL

| 线 | CPU | QEMU 机型 | 真实开发板 |
|---|---|---|---|
| `rtos` | Cortex-M4 | `netduinoplus2` | STM32F4 |
| `unix` | Cortex-A7 | `virt`（GICv2、通用定时器） | i.MX6ULL |

```
hal/             HAL：控制台、中断、时间、panic、上下文切换；MMU 与用户态接口
hal/arm-m/       Cortex-M 启动、SysTick、PendSV 端口
hal/arm-a/       Cortex-A 启动、异常桩、GICv2、通用定时器、MMU
lib/             freestanding 字符串辅助函数
tools/           Racket 构建工具（build、run、test、check、dist）
docs/            共享的手册章节、路线图、ADR、HISTORY

rtos/            Anvil
  kernel/          任务、调度器、tick、等待队列，每个原语一个文件（不含任何 CPU 相关代码）
  compat/          FreeRTOS 兼容层（按 FreeRTOS 的头文件布局）；AUTOSAR OS 兼容层（一个概念一个文件）
  examples/        一课一个文件；入口也在这里
  boards/          STM32F4 板级驱动与链接脚本
  docs/            Anvil 手册

unix/            Bellows
  kernel/          内核线程、ELF 加载器、进程（写时复制的 fork、execve、waitpid）与轮转调度器、
                   文件（设备、VFS、ROM 与 RAM 文件系统、管道）、mmap、sbrk、select、signal、mkdir
  compat/          POSIX 兼容层（unistd、fcntl、pthread、sys/mman、sys/select、signal、sys/stat）
  examples/        课例程序、shell、echo、cat、ls 与 env
  boards/          virt 板级驱动与链接脚本
  docs/            Bellows 手册
```

每个目录只能 include 比它更底层的层：内核只看得到 HAL 接口，不知道任何 CPU 或板子；
板级不会碰到别的板子；`rtos/` 下不 include `unix/` 的任何东西，反过来也一样。
`racket tools/build.rkt check` 强制这些规则，`test` 在编译前先跑它。

## 把其中一个系统带进项目

跑 Anvil 的产品不需要 Bellows，跑 Bellows 的项目也不需要 RTOS。`dist` 只打包
一条线和它依赖的东西，另一条线一个文件都不带：

```
racket tools/build.rkt dist rtos --version 0.1.0
# -> build/dist/anvil-0.1.0.zip
racket tools/build.rkt dist unix --version 0.1.0
# -> build/dist/bellows-0.1.0.zip
```

每个压缩包里只有一个目录（`anvil-0.1.0/` 或 `bellows-0.1.0/`），含该线的目录
（`rtos/` 或 `unix/`）、`hal/`、`lib/`、`tools/`、共享的手册章节、`LICENSE`，以及每个
文件的 `MANIFEST.sha1`。只打包 git 跟踪的文件，所以构建产物不会混进去；同一个提交
打出来的包字节完全一致。把这个目录放进项目，`racket tools/build.rkt build <track>`
原样可用。

## 范围与边界

| 领域 | 当前证据 | 边界 |
|---|---|---|
| rtos 启动 | QEMU netduinoplus2，USART1 控制台 | 未配置时钟树（PLL），仅使用 HSI |
| rtos 调度器 | 固定优先级、时间片轮转、`k_sleep`、保存 FPU 帧的 PendSV 切换 | — |
| rtos 功耗 | tickless 空闲：SysTick 单次定时到下一个 deadline，唤醒时补计 tick，板级 sleep/wake 钩子 | H1 之前无 stop 模式和 RTC 唤醒 |
| rtos 同步 | 信号量、优先级继承互斥、队列、事件组、内存池、tick 超时、ISR 安全的 give、中断注册 | — |
| rtos 定时器 | 单次和周期软件定时器，deadline 被 tickless 空闲尊重，回调由内核 timer 任务按到期顺序执行 | 无 FreeRTOS 定时器 API（`xTimerCreate`） |
| rtos compat | `rtos/compat/freertos`：任务、队列、信号量、互斥、事件组，仅静态分配 | 无软件定时器、流缓冲；无递归互斥（有意为之） |
| rtos compat | `rtos/compat/autosar`：声明式任务、事件、资源、闹钟、自旋锁、中断控制、钩子，X-macro 配置 | 无调度表、无多重激活、无任务切换钩子 |
| unix 启动 | QEMU virt，PL011 控制台，通用计数器作时基 | 程序以进程运行（M6），不再链接进镜像 |
| unix 中断 | GICv2 distributor 与 CPU interface、通用定时器 tick、软件触发中断、handler 注册 | handler 不嵌套；尚无线程可唤醒 |
| unix 功耗 | tickless 空闲：通用定时器单次定时到最早的唤醒点，唤醒时从计数器补计 tick，锁存的单次中断由 handler 确认而不计 tick | H1 之前只有 WFI 指令，无 WFE 和时钟门控 |
| unix 内存 | 内核在高半区（TTBR1），`startup.S` 里的引导页表，1 MB section，RAM 与设备两种属性，abort 报告出错地址（ADR 0004）；用户页表通过 HAL 池里的二级页表映射 4 KB 页（`HAL_MMU_L2_TABLES`） | 无大页、无 ASID（切进程即刷 TLB） |
| unix 用户态 | 程序运行在低半区，有自己的 TTBR0 页表和非特权 CPU 模式，`svc` 系统调用进出，用户态异常只终止程序，内核继续运行 | 无写时复制（M8） |
| unix ELF | 程序是独立于内核构建的 ELF 文件（`unix/boards/virt/user.ld`）；`k_elf_load` 解析，内核逐页映射并拷入（`k_page`） | 无动态链接 |
| unix 进程 | 最多 8 个进程，各自有地址空间；fork（写时复制：共享页只读，首次写入只拷那一 4 KB 页）、wait、exit，父进程回收僵尸进程，`waitpid` 等任意子进程，`execve` 带参数向量和环境从文件换程序（`environ`、`getenv`），ROM 镜像就地装入，RAM 或磁盘上的文件经 vnode 读入；sleep 若干 tick、mmap 匿名零页或文件（私有映射的写入留在进程内；共享映射在 munmap 与退出时写回文件）、munmap、sbrk 按需映射页、线程即共享一个地址空间的进程（`k_space`）、管道即文件 vnode（`k_pipe`：读空管道会阻塞，直到有写入或最后一个写端关闭——即文件结束；无人读时写入被拒绝）、dup、dup2、对一组描述符的 `select`、shell（`/bin/sh` 运行 `/bin/echo`、`/bin/cat`（复制描述符 0，或命令行上的每个文件）、`/bin/env` 与 `/bin/uptime`（开机以来的时间）：支持引号、`<`、`>`、`>>`（追加）、最多三个程序之间的 `|`、`&`、词中的 `*` 与 `?`（目录里匹配的名字），内建 `exit`、`cd`、`mkdir`、`rmdir`、`mv`、`ln`、`ln -s`、`mount`、`umount`、`sleep`、`NAME=value`（可带 `export`）与 `$NAME`，不带 `/` 的程序在 `PATH` 的每个目录里找；`waitpid` 带 `WNOHANG` 回收后台任务）、`stat`（类型与大小）、`opendir`/`readdir`/`closedir`、`/bin/ls`、基于 `sbrk` 的 `malloc`/`free`/`calloc`/`realloc`、对打开文件或磁盘的 `lseek`（`SEEK_SET`、`SEEK_CUR`、`SEEK_END`）；每页记录映射它的表数（`k_page.c`）；页缓存（`k_cache.c`：文件的页读入一次即保留，描述符读取、程序装入与文件映射共用同一页，写穿透，满时挤出无人映射的页） | 无优先级、无回写缓存与预读、无 MAP_FIXED、无优先级继承、无定时锁、shell 除环境外无变量（无 `unset`，程序前设置的名字归 shell，无 `$?`），通配符无 `[...]`、`**` 与排序，不报告后台任务结束，`ls` 无长格式，空闲块不合并 |
| unix posix | `unix/compat/posix`：`unistd.h`、`fcntl.h`、`pthread.h`、`errno.h`、`sys/mman.h`、`sys/select.h`、`signal.h`、`sys/stat.h`、`stdio.h`，全部是包在系统调用上的 static inline（open、read、write、lseek、close、dup、dup2、pipe、ftruncate、truncate、fsync、fork、waitpid、getpid、execv、execve、getenv、sbrk、sleep、mmap、munmap、select、select_timeout、pthread_create/join/exit/self/detach、pthread_mutex_lock/unlock、pthread_cond_wait/signal/broadcast、futex_wait/wake、sched_yield、signal、raise、kill、alarm、sigprocmask、mkdir、chdir、unlink、rmdir、link、rename、`opendir`/`readdir`/`closedir`、`stat`、`malloc`/`free`/`calloc`/`realloc`）；`errno` 是线程自有块里的一个字（每线程一页，r9 指向它），调用失败时由内核写入，另有 `strerror` 与 `perror` | 无 `__thread` 变量、不能在创建时指定分离属性、`select` 的超时不细于一个 tick（100 ms）、无 `sigaction` 结构体、`stat` 无 inode、属主、时间与权限 |
| unix 信号 | 十个信号沿用 POSIX 编号（`K_SIG_*`），每个进程一个 pending 字和一个阻塞字，切入进程时或系统调用返回时投递（`signal_take`），handler 以 r0 带信号号进入、经用户态 trampoline（`K_SYS_SIGRETURN`）恢复保存的寄存器，默认或忽略两种处置，`kill` 单个进程或其余全部进程，`sigprocmask`，以秒计的 `alarm` 由 tick 或 tickless 唤醒投递，`SIGKILL` 立即结束阻塞中的进程，向无人读的管道写入会发出 `SIGPIPE`，handler 随 fork 继承、被 exec 重置 | handler 不嵌套（运行期间其余信号全部阻塞）、无 `EINTR`（带 handler 的信号不打断阻塞调用）、被 kill 的父进程留下的孤儿仍是僵尸 |
| unix 调度 | 在 RUNNING 进程间轮转的调度循环（`k_proc_run`），进程可主动让出，或在 wait 等待仍在运行的子进程时阻塞（`K_SYS_YIELD`、`K_SYS_WAIT`，状态 BLOCKED），tick 中断在两个 tick 后抢占（`hal_user_preempt`），tick 计数可作系统调用读取（`K_SYS_TICKS`） | 无优先级、无 sleep、无定时唤醒（M8） |
| unix 文件 | 字符设备（`k_dev`，控制台即 `/dev/console`），路径由拥有它的文件系统逐段解析（`k_vfs`），目录用 read 逐项列出（`k_vfs_readdir`），打开文件描述在 fork 间共享（`k_file`），构建工具打包的 ROM 文件系统挂在 `/bin`（目录是记录套记录），exec 从中装入；可写的 RAM 文件系统挂在 `/tmp`，目录可由程序自己创建（`k_ramfs`，文件按页存放，`K_OPEN_CREAT` 建文件，`mkdir`、`unlink`、`rmdir`），路径相对每个进程的工作目录解析，`.` 和 `..` 由内核清理（`k_vfs_normalize`、`chdir`）；块设备作为 `/dev` 下的文件，每次搬运一个 512 字节扇区（`k_blk`：`/dev/vblk`，QEMU 的磁盘经 virtio-blk 驱动接在现代 virtio-mmio 传输层上，`unix/kernel/k_virtio_blk.c`）；磁盘文件系统挂在 `/disk`，文件在断电后仍在（`k_diskfs`：超级块、块位图、inode 表，每个文件 5 个直接块和一个间接块，目录是定长目录项，硬链接（inode 记录名字数，最后一个名字去掉才释放块），同一文件系统内可 `rename`，构建工具的 `mkfs` 以同一格式生成镜像，符号链接是 type 3 的 inode、目标文本放在第一个块里，由内核在路径最后一个分量上跟随（`k_vfs_lookup`，相对目标按链接所在目录解析，超过深度上限报 ELOOP；`symlink`、`readlink`、`lstat`），无缓存、无日志） | 目录项里不存 "." 和 ".."、RAM 文件系统无符号链接、路径中间的符号链接不跟随、不能跨文件系统改名、磁盘文件系统无缓存无日志、一次只有一个磁盘请求（轮询完成）、无扇区缓存、单个文件最大 68096 字节 |
| unix 线程 | 协作式轮转内核线程，静态数组，调用方提供栈，栈切换用汇编实现（`hal_ctx_switch`） | 无抢占（下一步：定时器触发让出） |
| 构建 | Windows 上 `tools/build.rkt build/run/test` | CI 在 Linux 上运行同一套测试 |
| 硬件 | 无 | 计划在 STM32F4 和 i.MX6ULL 上点亮 |

## 方向

内核不背历史包袱：现代 C、只做静态分配、`hal/` 与板级目录之外不出现 CPU 相关
代码、不使用 make 或 shell 脚本。历史遗留的 API 形态只存在于兼容层，每一处
都注明它为什么长成这样。见[路线图](docs/ROADMAP.md)、
[设计决策](docs/adr/0001-two-kernel-profiles.md)和[刻意不做的事](docs/HISTORY.md)。

[Kiln](https://github.com/turlamai-labs/kiln) 是 Racket 到 Cortex-M4 的编译器，
属于独立项目；后续里程碑可以让它以 Anvil 为目标。

## 参与

请使用 [Issues](https://github.com/turlamai-labs/anvil/issues)，并阅读
[CONTRIBUTING](CONTRIBUTING.md) 与 [SECURITY](SECURITY.md)。

[MIT](LICENSE)。
