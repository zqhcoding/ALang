
## 2026-12-20 Linux TSan 判据轮（随 #543 立案）

Linux x86_64 TSan 构建（bundle b4）定向三守卫零报告（sysmon getenv 预热修复后）；
两张守卫暴露新形态（jit attr-store SIGSEGV、reload 自身重载门失效），立 #543
（reviews/issues/issue_543_linux_tsan_round_findings_20261220.md）。#453 的同源
记录随 #543 交付。
