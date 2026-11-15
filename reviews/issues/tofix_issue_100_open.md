# tofix_issue_100 — 对端在服务端读取窗口内 reset 时，tcpRecvBytes 触发 malloc 双释放 abort

- **状态**: open（已确定性复现，未修复）
- **环境**: macOS arm64（deployed al，非 ASan 构建），`AL_MEM_DEBUG=0`
- **复现命令**: `output/bin/al tests/socket/test_recv_on_peer_reset.al`（复现用例已入库：`tests/socket/test_recv_on_peer_reset.al`，纯 stdlib，无第三方依赖）

## 症状

manual 监听器的服务循环内，对"客户端 connect → send → 立即 close（RST 落在服务端读取窗口）"的连接执行 `socket.tcpRecvBytes(conn, 4096, timeout)` 时，整个 VM 进程崩溃：

- 主形态 **SIGABRT（exit 134）**：libmalloc 报 `BUG_IN_CLIENT_OF_LIBMALLOC_POINTER_BEING_FREED_WAS_NOT_ALLOCATED`
- 偶发第二形态 **SIGSEGV（exit 139）**（6 次运行出现 1 次）
- 崩溃栈（多次独立采集一致）：
  `VM::InstCallMethod ← VM::InstCallMethodImm ← VM::RunCoroSlice ← VM::MnWorkerLoop`
- 崩溃时刻 vm frame 恒为服务函数内的 `tcpRecvBytes` 调用（复现用例中 fn=Server pc=30；aui 实际负载中 fn=_ServeConn pc=11，同一形态）

## 复现结构与确定性

80 轮风暴：客户端 `tcpConnect → tcpSend(36B 请求) → tcpClose`（无读取、无保持）；服务端协程 `tcpAccept → tcpRecvBytes → 回写/吞错 → tcpClose`。加固后的复现（accept 对内核竞态丢失的连接继续等）在 **2026-11-14 22:13 构建的最新二进制**上 6 次运行 2 次 SIGABRT——**崩溃在最新代码上仍间歇存在**，非旧构建遗留。aui 仓真实负载（web 传输层 8 客户端风暴）以约 1/10 概率触发同一签名——**真实浏览器对 `--web` 服务器的预连接在 accept 前关闭即可命中**，属可用性级缺陷。

## 预期行为

读取返回 EOF（void/空）或抛 socket 错误族（ConnectionError / ConnectionResetError / BrokenPipeError）；进程绝不 abort；服务循环继续。

## 初步定位线索

崩溃点在 VM 原生方法调用分派内部（InstCallMethod），而非 libsocket 的错误映射层——疑似停车 recv 的**错误恢复路径**（CoroUnblock resume 携带错误回协程）上，错误对象/缓冲区或 conn 句柄的生命周期与调用帧管理发生双释放。建议：

```bash
bash build.sh -A          # ASan 构建（注意：需同时以相同 flag 重建 socket 模块，避免混 ABI）
output/bin/al tests/socket/test_recv_on_peer_reset.al
```

用 ASan 钉出精确的 alloc/free 两端栈后修复。

## 验收

`output/bin/al tests/socket/test_recv_on_peer_reset.al` 连续 10 次运行全部 exit 0（复现脚本以 crash 标记与 served 计数为判据，容忍内核竞态丢失的个别连接但不容忍任何 abort）。
