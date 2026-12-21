# 509 — [modules/pty/中] pty 的 DA1 盲发响应透传进子进程输入缓冲，污染注入按键流

- **类别**: 原生模块正确性（Windows pty DA1 握手）
- **风险**: 中（raw 模式按键读取被 `ESC[?6c` 前缀污染；两个 pty 测试在 Windows 失败）
- **日期**: 2026-12-17
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_509_resolved.md`）。原状态记录：tofix（2026-12-17 开发方修复，待审计方验收）

## 实测行为

Windows 上两个 pty 测试读到的按键前三个字节是 27,91,63（`ESC [ ?`）而不是注入的方向键序列：

- `tests/pty/test_pty_rawmode_off_on_cycle.al`：期望 `GOT:27,91,66`（ESC[B），实测 `GOT:27,91,63`，
  全轮次失败（2026-12-16/17 基线记录）。
- `tests/pty/test_pty_popen_console_mode.al`：期望 `GOT:27,91,65`（ESC[A），实测 `GOT:27,91,63`，
  仅主轮失败（2026-11-24 的 issue_319 曾以"计时抖动"记录同一形态）。

两个子进程都恰好读 3 字节就停，说明子进程控制台输入队列的头三个字节就是 `ESC [ ?`。

## 取证（2026-12-17/18，Windows 主机，PTY_DA1_DBG 踪迹 + 输出流十六进制转储 + 抑制实验）

1. **当前 conhost 从不发出 DA1 查询**：pty 输出流的十六进制转储只有模式设置序列
   （`ESC[?9001h ESC[?1004h ESC[?1003;1006h ESC[?25l ESC[2J ESC[m ESC[H`）和子进程输出，
   整个会话没有一次 `ESC[c`——查询驱动应答路径在这类 conhost 上是死代码。
2. **盲发即污染源**：`test_pty_rawmode_off_on_cycle.al` 连续 5 次带踪迹运行，verdict 与盲发
   写入次数完全相关——3 次 PASS 全部 burstWrites=0（盲发 worker 被工作队列积压推迟到 pty
   关闭之后，一次都没写），2 次 FAIL 全部 burstWrites=1（盲发响应被 conhost 透传进子进程
   输入缓冲，成为 readRaw 读到的头三个字节）。
3. **完全抑制响应的会话**（PTY_DA1_SUPPRESS=1）：子进程正常启动、输出流正常，注入的 ESC[B
   在 7 秒内未到达子进程——单独一个探针形状下输入路径不通；但上一条的零写入测试轮次输入
   正常（差异在子进程的 os.popen 客户端附着），说明这类 conhost 的输入路径开关不在 DA1
   应答上，盲发响应没有任何正收益。
4. 结论：盲发的每一条响应要么落在解析器武装之前被丢弃（无用），要么落在之后被透传成
   子进程可见的输入（有害），不存在"被当作握手消费且不透传"的窗口。仓库内
   commit 31f69dc9c（2026-09-15）记录过同签名"raw-mode key reads saw ESC[?6c instead of the
   key"，当时归因为应答被"吞掉"；透传进输入流才是与 27,91,63 吻合的解释。

## 修复

删除盲发（Da1BurstWorker/Da1BurstTick/Da1CancelBurst 及注册表里的 cancel 插销）。保留
查询驱动应答路径并收敛为每 pty 至多应答一次（`Da1Entry::answered`）：对会发查询的 conhost
构建，第一条查询得到恰好一条应答；对不发查询的构建（当前主机实测），注册表一个字节都不写。
`PtyWrite` 不再调用取消接口。设计依据写入 `modules/pty/da1_handshake.h` 头注释。

## 守卫

`tests/pty/test_pty_rawmode_off_on_cycle.al` 与 `tests/pty/test_pty_popen_console_mode.al`（既有）：
修复后 Windows 主机五个 pty 用例（rawmode cycle、popen console mode、setrawmode reapply、
liveness key response、shift tab）单测全过，pty 类目套件 38/38 × 3 轮 Overall PASS。
`tests/ut/pty_da1/test_pty_da1.cc` 同步到新契约：删除盲发相关用例，新增"第二条查询不再应答"
用例（透传污染面的直接断言）。

## 复现命令

```
# Windows 主机
output\bin\al.exe tests\pty\test_pty_rawmode_off_on_cycle.al     # 修复前 GOT:27,91,63
output\bin\al.exe tests\pty\test_pty_popen_console_mode.al       # 修复前 GOT:27,91,63
```
