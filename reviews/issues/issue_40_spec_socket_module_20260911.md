# Issue #40: SPEC 的 socket 模块：把不存在的 setSockOpt/getSockOpt 写成已实现接口，双模式清单也标错

- **分类**：SPEC 一致性（原生模块 socket）
- **风险等级**：高（4 处把不存在的 API 写成已实现的接口）
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 本项处理完毕；需要改实现的已改实现，需要改 SPEC 的已更新 SPEC，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §BC6

## 现象（基线 `78cdcb41` 验证）

### 1. setSockOpt/getSockOpt 并不存在
SPEC 里有 4 处把它们写成已实现的接口：
- 函数总览表（5524 行区段 @78cdcb41）：`socket.setSockOpt(fd, level, opt, val) | (int, int, int, int) -> void | 同步 | 设置套接字选项（POSIX setsockopt 封装…）`；getSockOpt 在同一张表里。
- 完整签名与异常表（5837–5852 行区段）。
- §12.3.0 同步操作清单（5106 行区段；同一处还有 `fs.rmDir` 的旧名问题，归 #39）。
- 已知设计限制表（"未导出常量"这一条以该函数存在为前提）。

实现：`modules/socket/socket_module.cc` 只注册了 dnsResolve/tcpListen/tcpConnect/tcpSend/tcpRecv/tcpClose/udpBind/udpSendTo/udpRecvFrom/udpClose 这 10 个函数。全仓源码里没有 `setSockOpt` 的注册（`setsockopt` 只在 socket_raw.cc/socket_adapter.cc 内部使用）。

实测：`socket.setSockOpt(0, 1, 2, 3)` → `AttributeError: class 'socket' has no method 'setSockOpt'`。

### 2. §12.3.2 开头段落把双模式清单标错了
5503 行区段写着：客户端函数（`dnsResolve`/`tcpConnect`/`tcpSend`/`tcpRecv`/`udpBind`/`udpSendTo`/`udpRecvFrom`）为双模式。其中 `tcpSend`、`udpBind` 实际是同步函数。这一句和另外五处都矛盾：同节函数表（5517/5520 行区段的"同步"列）、逐函数的"协程要求：同步函数"说明、§12.3.0 的双模式清单、§13.7，以及实现（`socket_adapter.cc` 里的 SocketTcpSend/SocketUdpBind 没有 CoroBlock）。判定为孤立的笔误。

### 3. 杂项
- §12.3.0"数值溢出（如 int 转 int32 溢出）抛 OverflowError"（5100 行区段）没有实现支撑：端口参数只是静默截断。实测 `tcpConnect("127.0.0.1", 99999999999)` 得到 ConnectionRefusedError，不是 OverflowError。"TCP 端口（1-65535）"也没有校验。
- 5053 行区段把 `tcpRecv`（接收数据）归到"协程状态查询类"，这一分类和实际内容不符（与 #39 同批处理）。
- 5619 行区段 tcpListen 示例的注释"关闭（用 udpClose 不准确，应改为 tcpClose 但监听 fd 用 close）"是遗留下来的编辑批注，和正文与函数表（`udpClose` 可以关闭监听句柄）冲突。
- 失效引用：4935 行区段 `SetEntryDirectory` 的行号已过时；5186 行区段"见 §12.3.1.x Match 方法"，但没有这个编号的小节。

## 复现

```bash
./output/bin/al -c 'import socket
socket.setSockOpt(0, 1, 2, 3)'   # AttributeError: class 'socket' has no method 'setSockOpt'
```

## 修复方案建议（供开发者合入）

1. 4 处 setSockOpt/getSockOpt 的内容删掉，或者明确标注"计划中、未实现"（如果决定实现，另开功能单）。
2. 5503 行区段的双模式清单里删去 `tcpSend`、`udpBind`。
3. OverflowError 那一句删掉或标注"未实现"（或者把端口范围校验单独做成任务）。
4. 删掉 5619 行区段括号里的编辑批注；更新失效引用。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；http 侧的同类问题归 #41
