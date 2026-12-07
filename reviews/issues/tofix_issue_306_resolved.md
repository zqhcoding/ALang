# tofix_issue_306: .alc 缓存指纹折入编译器语义版本

- **状态**: resolved（2026-12-07 审计方验收：守卫 test_alc_compiler_version_fingerprint.al 直跑 PASS）
- **根因**: `.alc` 缓存头只带 opcode 表指纹，编译器行为变更不改 opcode 集时陈旧缓存
  仍被接受，缺陷可被旧缓存长期掩蔽。
- **修复**（提交 `133458a1b`）: 缓存指纹折入编译器语义版本/内容哈希（与 #315 的
  BuildId 方案同批），语义版本随载荷格式同提交翻版。
- **守卫**: `tests/cache/test_alc_compiler_version_fingerprint.al`。
- **验证**: cache 类目 6/6 ×3 轮全绿；端到端 mtime 核对见提交记录。
