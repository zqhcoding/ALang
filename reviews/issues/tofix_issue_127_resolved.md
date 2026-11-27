# tofix_issue_127: 模块晚到完成帧生命周期

- **修复提交**: 1b5b4902
- **根因**: fs/os/pty/time-pool/http 无 abandon 钩子，dnsResolve 后台线程无 retain，cancel+句柄释放后，晚到的完成回调触发 UAF（释放后使用）
- **修复**: 放弃型停泊保持 registry pin，迟到完成被显式消费（ConsumeAbandonedNativePark/ReleaseAbandonedPark）
- **开发方验证**: 守护 test_co_os_cancel_late_delivery ×3 轮绿
- **审计方验收（2026-10-10）**: 守卫 ×3 模式 + 全量套件绿
