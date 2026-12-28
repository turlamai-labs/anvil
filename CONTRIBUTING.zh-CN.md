# Contributing

**[English](CONTRIBUTING.md)** · 简体中文

## 基本规则

- 修改已有 ADR 的设计前先读 `docs/adr/`。决策改变时写一份新 ADR 取代旧的，不要
  改写历史。
- 添加任何"为了兼容"的东西之前先读 `docs/HISTORY.md`。内核不背历史包袱；历史只能
  存在于 `compat/`，而且每一个缺陷都要配注释说明原因。
- `kernel/` 不含 CPU 相关代码：没有内联汇编、没有寄存器地址、没有针对某块板子的
  `#ifdef`。这些只能放在 `hal/` 或 `boards/`。
- C 以 `-std=c2x -Wall -Wextra -Werror` 编译，警告即失败。使用 `<stdint.h>` 类型和
  `<inttypes.h>` 格式宏。
- 构建系统只有 `tools/build.rkt`。不要加入 make、cmake、Python 或 shell 脚本，
  需要什么就扩展这个 Racket 工具。

## 流程

1. 先开 issue，说明改动内容和所属里程碑（见 `docs/ROADMAP.md`）。
2. 从 `main` 拉分支，改动要带测试。
3. 内核改动需在 `tools/build.rkt` 中新增或更新冒烟测试的预期输出，让
   `racket tools/build.rkt test` 在 QEMU 下验证新行为。
4. 文档改动以英文手册为真源；README 改动时同步更新 `README.zh-CN.md`。
5. 提 PR，CI 通过后合并。

## 提交信息

标题用祈使语气，不超过 72 个字符，必要时带里程碑或区域前缀（`M2: ...`、
`hal: ...`）。正文解释为什么改，而不是改了什么。

## 报告问题

附上 `racket tools/build.rkt test` 的输出、QEMU 版本；硬件问题附上板子和时钟配置。
发帖前先脱敏公司机密信息。
