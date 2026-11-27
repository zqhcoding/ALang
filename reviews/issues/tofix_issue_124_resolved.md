# tofix_issue_124: channel 交接引用计数下溢

- **修复提交**: d2944699
- **根因**: rendezvous/channelSelect 交接路径缺少 pin 所有权配平，传输对象出现 net -1，被提前释放
- **修复**: rendezvous/select 交接的 pin 所有权配平
- **开发方验证**: 守护用例 test_co_channel_rendezvous_object / test_co_channel_select_object_handoff 各 ×3 轮全绿
- **审计方验收（2026-10-10）**: 双守卫 ×3 模式 27/27 + 全量套件 1130/1114/247 绿
