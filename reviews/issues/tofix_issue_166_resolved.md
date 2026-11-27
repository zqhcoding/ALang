# tofix_issue_166: 未终结调用被静默丢弃

- **修复提交**: eda11e7f
- **根因**: ParseCallArgs 有两处静默出口：print("A" 这类漏括号的调用被静默丢弃，且没有任何诊断
- **修复**: 两处静默出口改为报出响亮的 unterminated call 编译错误；合法续行形态显式保持
- **开发方验证**: 守卫 test_unterminated_call_silent_drop 转绿；连带修正 path 两测试文件的漏括号（此前放大了假绿）
- **审计方验收（2026-10-10）**: 守卫 ×2 轮绿 + path 测试恢复生效 + 合法续行探针未被误伤
