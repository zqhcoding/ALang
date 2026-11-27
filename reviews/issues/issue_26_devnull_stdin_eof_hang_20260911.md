# Issue #26: 非常规文件字符设备 stdin（`< /dev/null` 类）四读路径 EOF 挂起（macOS 复现，既有限缺口非 #24 回归）

- **日期**：2026-09-11（#24 验收过程中由审计方探针发现）
- **风险等级**：中（`al prog.al < /dev/null` 是 nohup/CI 常见形态；挂起无诊断）
- **状态**：resolved（2026-09-11 审计方验收通过，见 tofix_issue_26_resolved.md）
- **与 #24 的关系**：与 #24 同一根因——macOS kqueue 对**不产生 EOF 边沿的描述符**接受 `WatchFd` 注册后，协程停车等一个永不到达的事件。#24 修复系列（`1d053126`..`7725a4a7`）以 `StdinIsRegularFile()`（`fstat S_ISREG`）把**常规文件**引到同步读；`/dev/null` 是字符设备，`S_ISREG` 为假，仍走事件路径 → 挂起。

## 复现（macOS arm64 / Apple M4，2026-09-11 实测）

```bash
timeout 8 ./output/bin/al --code 'x = readRaw(1)
<: "void=" + str(x == void)' < /dev/null     # → rc=124 挂起
timeout 8 ./output/bin/al --code 'x = input()
<: "void=" + str(x == void)' < /dev/null     # → rc=124 挂起
timeout 8 ./output/bin/al --code 'x = readLine()
<: "void=" + str(x == void)' < /dev/null     # → rc=124 挂起
timeout 8 ./output/bin/al --code 'x : int = 0
x >: int' < /dev/null                        # → rc=124 挂起（应为可捕获 EOFError）
```

## 非回归证据（静态）

修复前基线 `a730fa35` 的四条读路径（readRaw/readLine/input/InstStdCin）同步回退全部位于
`WatchFd` **失败**分支内（`vm.cc` 4 处 `WatchFd(eventLoop_, STDIN_FILENO, ...)` 后的
`if (ret != 0)` 块）；macOS kqueue 对 /dev/null 的 `WatchFd` 成功 → 事件路径 → 停车。
修复前后对 /dev/null 行为一致，#24 系列未引入回归、也未（超出其声明范围）修复本子类。

## 边界澄清

- 管道（写端关闭）与常规文件：#24 修复后 EOF 正常（套件 769/769 含 .input 重定向与 FIFO 的混合场景）。
- 非 TFTY 场景 tty：未测（交互形态）。
- Linux/Windows 对 `/dev/null` 的行为：本机不可测——Linux epoll 对字符设备的注册行为与
  Windows `PollStdinOnce` 对 `NUL` 设备的覆盖均待验证；若 Windows 路径已覆盖（`PollStdinOnce`
  注释声称处理 disk/console/pipe），可能仅 POSIX 侧需修。

## 修复方向建议（供开发方评估）

`StdinIsRegularFile()` 推广为「同步安全描述符」判定：`S_ISREG || （字符设备且非 tty）`
（tty 保留事件路径以支持逐键交互与 `setRawMode`）。或统一在读停车前做一次
`select/poll` 预检：不可达 EOF 的描述符直接走同步读。注意 `78cdcb41` 的非协程阻塞读路径
（`SyncReadLineKeepTerminator`）已证明同步读对 /dev/null 立即 EOF，读原语的协程路径
复用该helper 即可覆盖本场景。

## SPEC 引用

§12.3 内置 I/O 函数（EOF 三态辨析块：EOF 是输入流状态，读取原语必须能到达它）。
