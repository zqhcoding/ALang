# tofix_issue_162: stdout 反压下的尾部丢失与吞吐骤降

- **修复提交**: df6cdf25
- **根因**: 两种形态：形态 1 是内核级 pty outq 尾部丢弃（非阻塞写加立即 exit）；形态 2 是内核 1024B 粒度问题，不是丢唤醒
- **修复**: VM::RestoreStdoutAtExit，在 ~VM 与 EmergencyReleaseAll 两处挂点：冲刷 parked 余量，并把 fd1 恢复为阻塞
- **开发方验证**: 守卫 tests/io/test_stdout_backpressure_pty_reader 重新定标，45/45 断言双轮 PASS
- **审计方验收（2026-10-10）**: 守卫 69s 双腿 ×2 轮绿，退出冲刷路径已核验（win-host 构建的连带修复见 #170）
