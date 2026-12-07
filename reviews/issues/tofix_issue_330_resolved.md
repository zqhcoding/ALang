# tofix_issue_330: DA1 应答句柄 use-after-close 竞窗

- **状态**: resolved（2026-12-07 审计方验收：Windows 实机守卫通过（票内记录）；macOS 侧编译通过、DuplicateHandle 双路径在树）
- **根因**: `modules/pty/da1_handshake.cc` 的应答路径在锁内拷贝 `HANDLE` 值，解锁后
  再 `WriteFile`。`Da1Unregister` 摘表后在锁外 `CloseHandle`；Windows 句柄值关闭后
  立即可能被进程内新对象复用，应答可能（5 字节 `ESC[?6c`）写进无关句柄。原注释
  「a close racing the write only fails the write」在句柄复用场景不成立。
- **修复**: `Da1BurstTick` 与 `Da1OnOutputChunk` 在注册表锁内用 `DuplicateHandle`
  生成私有句柄副本，锁外写副本，写完 `CloseHandle` 自己的副本。注册表 close 与应答
  写不再共享同一句柄值；`DuplicateHandle` 本身不阻塞，`WriteFile` 仍在锁外。
- **验证**:
  - 本机（macOS）构建不编译该 `_WIN32` 源，无回归面。
  - Windows 构建主机（x64/MSVC，增量构建）：`test_pty_liveness_key_response.al`、
    `test_pty_io.al`、`test_pty_lifecycle.al`、`test_pty_write_str_nul.al` 全部 PASS，
    覆盖 DA1 握手应答与写入路径。毫秒级 close/write 交错仍以代码时序论证为准。
- **验收门槛**: Windows 实机 pty DA1/burst churn 零错投递；锁序论证闭合。
