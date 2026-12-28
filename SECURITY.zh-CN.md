# 安全策略

**[English](SECURITY.md)** · 简体中文

Anvil 是一个教学操作系统。目前没有网络协议栈、没有用户账户、没有权限模型；Unix
profile 在里程碑 M3 之前不开启 MMU。

## 报告漏洞

请到 <https://github.com/turlamai-labs/anvil/security/advisories/new> 创建私密安全
公告，附上 profile（`rtos` 或 `unix`）、里程碑、QEMU 命令和
`racket tools/build.rkt test` 的输出。不要发布公司机密材料。

## 范围

欢迎报告：内核中可从任务或系统调用触发的内存安全错误；RTOS API 的中断安全错误
（标注为 ISR 安全的函数实际不安全）；`tools/build.rkt` 中执行不可信输入的问题。
不在范围内：路线图已列为未来工作的加固项。
