# tofix_issue_157: CRLF 源拒收

- **修复提交**: 2ea94961
- **根因**: ReadLine 不剥行尾 CR，CRLF 源报 unrecognized character
- **修复**: ReadLine 剥除行尾 CR（文件流与 eval 串流统一）；孤立 CR 保持拒绝，错误消息输出转义形式以便检索
- **开发方验证**: 守卫 test_crlf_source_eval_parse 转绿；SPEC §17.5 同步
- **审计方验收（2026-10-10）**: 守卫 ×2 轮，另跑文件路径探针（CRLF 正常、孤立 CR 报 0x0d）
