# tofix_issue_166 — 未终结调用静默吞

- **修复提交**: eda11e7f
- **根因**: ParseCallArgs 两处静默出口：print("A" 等漏括号零诊断静默丢弃
- **修复**: 两处静默出口改响亮 unterminated call 编译错误；合法续行形态显式保持
- **红方验证**: 守卫 test_unterminated_call_silent_drop 转绿；连带修正 path 两测试文件漏括号（假绿放大器）
- **蓝军验收（2026-10-10）**: 守卫 ×2 轮绿 + path 测试恢复生效 + 合法续行探针不误伤
