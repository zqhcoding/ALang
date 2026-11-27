# tofix_issue_330: DA1 应答句柄 use-after-close 竞窗

- **状态**: tofix（2026-11-27，待审计方验收；Windows 实机复跑待补）
- **根因**: `modules/pty/da1_handshake.cc` 的应答路径在锁内拷贝 `HANDLE` 值，解锁后
  再 `WriteFile`。`Da1Unregister` 摘表后在锁外 `CloseHandle`；Windows 句柄值关闭后
  立即可能被进程内新对象复用，应答可能（5 字节 `ESC[?6c`）写进无关句柄。原注释
  「a close racing the write only fails the write」在句柄复用场景不成立。
- **修复**: `Da1BurstTick` 与 `Da1OnOutputChunk` 在注册表锁内用 `DuplicateHandle`
  生成私有句柄副本，锁外写副本，写完 `CloseHandle` 自己的副本。注册表 close 与应答
  写不再共享同一句柄值；`DuplicateHandle` 本身不阻塞，`WriteFile` 仍在锁外。
- **验证**:
  - 本机（macOS）构建不编译该 `_WIN32` 源，无回归面。
  - Windows 实机：需复跑 pty DA1 守卫族与 burst churn 采样，确认零错投递；时序论证
    见单。本机无法执行该面。
- **验收门槛**: Windows 实机 pty DA1/burst churn 零错投递；锁序论证闭合。
