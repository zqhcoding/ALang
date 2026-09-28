# Issue #106 — [协程/中·既有] stress 调度下 co 原生模块函数结果偶发错误

- **分类**: 协程运行时（原生模块调用 × stress 调度）
- **风险**: **中**（stress 下 `co fs.exists(<存在文件>)` 的 .result 偶发 false——结果值错误而非丢失；基线 804e19fb 复现 6/6，非本批引入）
- **日期**: 2026-09-28
- **状态**: open

## 现象

`AL_CO_SCHED_STRESS=on` 下 `tests/coroutine/test_audit_variants.al` 的
"co native function result" 断言（`co fs.exists("A_LANG_SPECIFICATION.md")` →
result 应为 true）持续失败（6/6）。stress 微切片 + 强制 worker 交接放大了原生模块
调用的 per-call 共享字段竞态（§13.14 v1 限制：原生模块调用在 worker 间粗粒度串行）。

## 根因方向

co 包装的原生函数调用在 stress 强制交接下的 resume 上下文/结果槽位竞态；
对照 test_park_registry_dedup + stress 的 SIGABRT（同批验证发现的另一个 stress
既有问题，dump 显示 worker 线程栈 abort）。

## 复现

`AL_CO_SCHED_STRESS=on timeout 60 output/bin/al tests/coroutine/test_audit_variants.al`
