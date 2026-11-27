# tofix_issue_81: 字节码 dump TryEnter 旧 <<20 布局解码

- **来源**: issue_81_tryenter_dump_stale_decode_20260923.md
- **根因**: dump 解码器未随 64 位打包更新
- **修复**: 按 (catchPc<<32)|varIndex 解码（72572ba7）
- **验证**: tests/cache/test_tryenter_dump_decode.al 转正（catchPc=6）
- **验收**: 2026-09-27 审计方验收通过，按 §3.2.1 流程重命名为 tofix_issue_81_resolved.md 并关闭。
