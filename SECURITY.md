# Security policy

**English** · [简体中文](SECURITY.zh-CN.md)

Anvil is a teaching operating system. It has no network stack, no user
accounts and no privilege model yet; the Unix profile runs with the MMU off
until milestone M3.

## Reporting a vulnerability

Open a private security advisory at
<https://github.com/turlamai-labs/anvil/security/advisories/new>. Include the
profile (`rtos` or `unix`), the milestone, the QEMU command and the output of
`racket tools/build.rkt test`. Do not post company-confidential material.

## Scope

Reports are welcome for: memory-safety errors in the kernels reachable from a
task or a system call, interrupt-safety errors in the RTOS API (a function
documented as ISR-safe that is not), and anything in `tools/build.rkt` that
executes untrusted input. Out of scope: missing hardening that the roadmap
already lists as future work.
