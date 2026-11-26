# tofix_issue_80 — .alc 载荷无完整性校验（SIGABRT / 执行损坏载荷）

- **来源**: issue_80_alc_payload_integrity_sigabrt_20260923.md
- **根因**: IsValid 只校验源文件；反序列化失败只记 LOG，不抛异常；失败计数没有上限
- **修复**: 新增载荷校验和、fail-fast（失败即中止）的反序列化、以及失败计数上限（fbb164ae；kCacheVersion 按 Owner 规则保持 1，eb6d7b6f 已留分诊记录）
- **验证**: tests/cache/test_alc_corruption_robustness.al 全场景转正（截断/交换/零长/损坏头）
- **验收**: 2026-09-27 蓝军验收通过，按 §3.2.1 流程重命名为 tofix_issue_80_resolved.md，本单了结。
