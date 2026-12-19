# tofix_issue_509 — pty 移除 DA1 盲发，查询驱动应答收敛为每 pty 至多一次

- **状态**: tofix（2026-12-17 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_509_pty_da1_second_response_passthrough_20261217.md`

## 根因

取证结论（带 PTY_DA1_DBG 踪迹的 5 连跑 + 输出流十六进制转储 + 抑制实验）：当前 conhost 从不
发出 DA1 查询；盲发（spawn 后 10×100ms）的响应要么在解析器武装前被丢弃，要么被透传进子进程
控制台输入缓冲成为按键流污染。测试 verdict 与盲发写入次数完全相关：写入 0 次 → PASS，
写入 1 次 → FAIL（子进程 readRaw 读到 `ESC[?6c` 的头三个字节）。

## 修复

- 删除盲发路径：`Da1BurstWorker`/`Da1BurstWorkerCtx`/`Da1BurstTick`/`Da1CancelBurst` 及
  `Da1Entry::cancel` 插销、`PtyWrite` 的取消调用。
- 保留查询驱动应答并收敛为每 pty 至多一次（`Da1Entry::answered`）：会发查询的 conhost 构建
  第一条查询得到恰好一条应答；不发查询的构建零写入。注册表 API 收敛为
  `Da1Register(key, pipeDup)` / `Da1Unregister` / `Da1OnOutputChunk`。
- `tests/ut/pty_da1/test_pty_da1.cc` 同步新契约（删盲发用例，新增二条查询抑制用例）。

## 验证记录（Windows 主机，2026-12-18）

- 五个 pty 用例单测全过：rawmode off/on cycle（修复前全轮失败）、popen console mode（修复前
  主轮失败）、setrawmode reapply、liveness key response、shift tab。
- pty 类目套件 38/38 × 3 轮，Overall PASS。
- ut/pty_da1 编译并运行通过（Windows UT 套件轮次内验证）。
