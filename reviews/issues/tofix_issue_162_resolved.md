# tofix_issue_162 — stdout 反压尾部丢失/吞吐塌缩

- **修复提交**: df6cdf25
- **根因**: 形态1=内核级 pty outq 尾部丢弃（非阻塞写+立即 exit）；形态2=内核 1024B 粒度非丢唤醒
- **修复**: VM::RestoreStdoutAtExit（~VM 与 EmergencyReleaseAll 双挂点：冲刷 parked 余量 + fd1 翻回阻塞）
- **红方验证**: 守卫 tests/io/test_stdout_backpressure_pty_reader 重定标 45/45 断言双轮 PASS
- **蓝军验收（2026-10-10）**: 守卫 69s 双腿 ×2 轮绿 + 退出冲刷路径核验（win-host 构建连带修复见 #170）
