# 17 — 内存与泄漏治理（Memory and Leak Governance）

| 章节 | 目录 | 断言面 |
|---|---|---|
| 17.1.1 纯 RC 语义 | 1_pure_rc/ | eager 死亡 + 纯 rc 环保留 + 模式选择器 |
| 17.1.2 生命周期与终结器 | 2_lifecycle_finalize/ | __finalize 一次性 + 异常吞并 |
| 17.1.3 所有权树 | 3_ownership_tree/ | 容器边真实持有 + census 桶和恒等式 |
| 17.2.3 显式断环 | 4_explicit_break/ | collect("cycle") 收敛回收 + weak 边 |
| 17.2.4 宿主所有权 | 5_host_ownership/ | 原生记账面可观测 |
| 17.3.1 collect | 6_collect/ | lastCollect 面 + 非法 mode |
| 17.3.2 stats/liveCount/mode | 7_stats_surface/ | 字典全键 + 类名解析 + 未知名报错 |
| 17.3.3 audit/findCycles/retainers | 8_diagnostics/ | 两步协议 + holder 点名 |
| 17.3.4/17.5.3 snapshot/diff/rcAudit | 9_rc_audit/ | 档案/差分 + corrupt==0 硬不变量 |
| 17.4 canary | 10_canary/ | 门缺省关 + 指纹基线在库 |

复用守卫（不另立）：17.2.1/17.2.2 指向 §7.1.2/§15.5 的既有镜像；17.5.1
三模式行为 = tests/gc/test_gc_module_mode_matrix.al；17.5.2 开关域 =
test_gc_module_growth_alarm/test_gc_module_alloc_sites.al；17.5.4 速查表为
方法论指引无镜像。
