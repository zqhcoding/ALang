# tofix_issue_153 — 空类名解析 SEGV

- **修复提交**: 5f27edba
- **根因**: class 后缺类名直接接花括号时解引用 nullptr（rc=139 无诊断）
- **修复**: ParseClassDef 带位拒绝（expected class name after 'class'）
- **红方验证**: 守卫 test_class_anon_name_parse_segv 转绿
- **蓝军验收（2026-10-10）**: 守卫 ×2 轮绿 + 全量套件绿；原 open 系状态行未同步
