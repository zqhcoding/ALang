# tofix_issue_161: 驻留池中的运行时字符串未回收

- **修复提交**: 052d82d2
- **根因**: MakeDataString ≤256B Intern 分支使唯一短运行时字符串永久驻留为 GC 根（300k 迭代 +47MB）
- **修复**: MakeDataString 全量 StoreUnique，编译期常量/标识符/InternDeep 保持 Intern
- **开发方验证**: 守卫 test_gc_ex_payload_string_retention 的泄漏测试腿从 +47MB 降到 +32KB，通过；SPEC §22.5 + baselines 勘误
- **审计方验收（2026-10-10）**: .env 固定阈值的守卫 ×2 轮通过
