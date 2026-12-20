# O-5 — capability.setQuota("coroutines", 0) 报错文案自相矛盾

- **类别**: 观察项（`reviews/audit_report_20261219.md` §7 O-5）
- **日期**: 2026-12-20
- **状态**: tofix（开发方修复，待审计方验收）

## 现象

`capability.setQuota("coroutines", 0)` 抛
`the ceiling must be >= 1 (0 means unlimited)`——括号里的说明与同一句的前半自相矛盾
（"0 表示无限" 但调用本身要求 ≥1）。

## 修复

`module_api.cc` `CapabilitySetQuotaFn` 的文案改为
`the ceiling must be >= 1; unlimited is the default, not a value this call accepts`：
无限是默认态（quota 读数为 0），不是该调用接受的取值。`tests/safety/tuning_child_raise.al`
第 38 行的同款注释同步。

## 守卫

无新守卫：O-5 是文案面。`tests/safety/tuning_child_raise.al`（审计方资产）的非正
取值拒绝断言行为不变，注释同步；safety 类目聚焦套件 `--fresh` 六轮全绿。

## 验证记录（macOS arm64，release 构建，2026-12-20）

- `setQuota("coroutines", 0)` 与 `setQuota("coroutines", -3)` 均抛新文案；`quota("coroutines")`
  读数仍为 0（默认无限语义不变）。
