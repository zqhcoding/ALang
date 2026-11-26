# tofix_issue_133 — Windows ConPTY 启动 DA1 应答为固定 ~1s 盲爆发，负载下全部应答被丢弃，子进程输入永久死锁

- **根因**:
  `Da1WriterFunc` 是固定 10 次 Sleep(100ms) 的盲目爆发写入：既不观测 ConPTY 是否已在输出流中发出
  DA1 查询（`ESC[c`），也不验证应答是否生效。ConPTY 的输入解析器在 spawn 后某时刻才就绪，并
  丢弃此前写入的一切。系统负载高、启动慢时，10 次应答全部落在窗口外被丢弃，输入门永不
  打开（实测并发负载下 8/8 会话 `da1query=false, inputAlive=false`）。
- **修复**（`modules/pty/`）:
  - 新增 `da1_handshake.{h,cc}`：每 pty 一条的握手注册表（键为原始 inWrite 句柄值，全程互斥
    锁保护），持有应答写管道副本、爆发停止标志、跨多次读取拆分的查询状态；注销（pty 关闭）时取消
    爆发并关闭管道副本。
  - 查询驱动确定性握手：输出读路径（PtyRead 同步路径与异步 worker）对每个输出块经
    `Da1OnOutputChunk` 扫描 DA1 查询，命中即在输入管道上立即写应答（`ESC[?6c`），每次查询
    应答恰好一次。末尾 2 字节跨读携带，拆分在两次读取之间的查询仍能匹配。
  - 启动盲爆发仅保留为保底处理（宿主尚未读任何输出之前的窗口期）：~1s × 100ms tick。查询驱动
    应答一旦发出即取消爆发（残余盲写只会在 ConPTY 解析器内与用户按键相撞）。PtyWrite
    （用户输入开始流动）同样只取消爆发、保留查询驱动应答。
  - 写序保持原有保证：用户写先在同锁下取消爆发再写按键，爆发应答不会滞后于用户数据写入。
- **验证**（Windows x64 release）:
  - C++ UT `tests/ut/pty_da1/`（11 例）：注册/注销与未注册键安全（含双注销）、burst（爆发写）
    tick 与取消、输出块匹配（含跨读拆分）、两次查询两次应答、查询应答停止爆发，全部通过。
  - pty 类目回归 `tests/run.ps1`（19 例 × 2 轮：默认轮与单 worker 轮 AL_CO_MAXPROCS=1）
    全过，含 `test_pty_liveness_key_response`、`test_pty_stdin_starvation`、
    `test_pty_write_bytewise` 等对调度和输入时序敏感的用例。
- **状态**: resolved（2026-10-06）
