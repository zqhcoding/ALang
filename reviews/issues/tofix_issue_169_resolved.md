# tofix_issue_169: setRawMode 漏清 IEXTEN

- **修复提交**: 3e0b6ba5
- **根因**: EnableRaw c_lflag 掩码缺 IEXTEN，^V(VLNEXT)/^O(VDISCARD) 被 line discipline 截获丢弃
- **修复**: 掩码补 IEXTEN（对齐 cfmakeraw）
- **开发方验证**: pty 守卫 test_pty_rawmode_iexten_vlnext 真 tty 断言逐字节交付转绿；基线 RED 复核一致
- **审计方验收（2026-10-10）**: 守卫 ×2 轮绿 + vm.cc:1226 掩码核验
