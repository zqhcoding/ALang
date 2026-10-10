# tofix_issue_161 — 驻留池运行时字符串滞留

- **修复提交**: 052d82d2
- **根因**: MakeDataString ≤256B Intern 分支使唯一短运行时字符串永久驻留为 GC 根（300k 迭代 +47MB）
- **修复**: MakeDataString 全量 StoreUnique，编译期常量/标识符/InternDeep 保持 Intern
- **红方验证**: 守卫 test_gc_ex_payload_string_retention 泄漏腿 +47MB→+32KB 转绿；SPEC §22.5 + baselines 勘误
- **蓝军验收（2026-10-10）**: .env 钉阈值守卫 ×2 轮绿
