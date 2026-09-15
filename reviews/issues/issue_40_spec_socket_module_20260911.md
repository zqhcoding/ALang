# Issue #40: SPEC socket 模块：setSockOpt/getSockOpt 虚构 API + 双模式清单误标

- **分类**：SPEC 一致性（原生模块 socket）
- **风险等级**：高（4 处把不存在的 API 当已实现接口文档化）
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项闭环；实现修复或 SPEC 刷新已落地，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §BC6

## 现象（基线 `78cdcb41` 验证）

### 1. setSockOpt/getSockOpt 不存在
SPEC 4 处将其当作已实现接口：
- 函数总览表（5524 行区段 @78cdcb41）：`socket.setSockOpt(fd, level, opt, val) | (int, int, int, int) -> void | 同步 | 设置套接字选项（POSIX setsockopt 封装…）`；getSockOpt 同表。
- 完整签名与异常表（5837–5852 行区段）。
- §12.3.0 同步操作清单（5106 行区段，同处还有 `fs.rmDir` 旧名问题，归 #39）。
- 已知设计限制表（"未导出常量"条目以该函数存在为前提）。

实现：`modules/socket/socket_module.cc` 仅注册 dnsResolve/tcpListen/tcpConnect/tcpSend/tcpRecv/tcpClose/udpBind/udpSendTo/udpRecvFrom/udpClose 共 10 个函数；全仓源码无 `setSockOpt` 注册（`setsockopt` 仅在 socket_raw.cc/socket_adapter.cc 内部使用）。

实测：`socket.setSockOpt(0, 1, 2, 3)` → `AttributeError: class 'socket' has no method 'setSockOpt'`。

### 2. §12.3.2 开头段落双模式清单误标
5503 行区段："客户端函数（`dnsResolve`/`tcpConnect`/`tcpSend`/`tcpRecv`/`udpBind`/`udpSendTo`/`udpRecvFrom`）为**双模式**"。其中 `tcpSend`、`udpBind` 实为**同步**：与同节函数表（5517/5520 行区段"同步"列）、逐函数"协程要求：同步函数"说明、§12.3.0 双模式清单、§13.7 及实现（`socket_adapter.cc` 的 SocketTcpSend/SocketUdpBind 无 CoroBlock）五方矛盾，属孤立笔误。

### 3. 杂项
- §12.3.0"数值溢出（如 int 转 int32 溢出）抛 OverflowError"（5100 行区段）无实现支撑：端口参数静默截断（实测 `tcpConnect("127.0.0.1", 99999999999)` → ConnectionRefusedError，非 OverflowError）；"TCP 端口（1-65535）"也无校验。
- 5053 行区段把 `tcpRecv`（数据接收）归入"协程状态查询类"，分类名实不符（归 #39 同批）。
- 5619 行区段 tcpListen 示例注释"关闭（用 udpClose 不准确，应改为 tcpClose 但监听 fd 用 close）"为遗留编辑批注，与正文/函数表（`udpClose` 可关闭监听句柄）冲突。
- 失效引用：4935 行区段 `SetEntryDirectory` 行号过时；5186 行区段"见 §12.3.1.x Match 方法"无此编号小节。

## 复现

```bash
./output/bin/al -c 'import socket
socket.setSockOpt(0, 1, 2, 3)'   # AttributeError: class 'socket' has no method 'setSockOpt'
```

## 修复方案建议（供开发者合入）

1. 4 处 setSockOpt/getSockOpt 内容删除或明确标注"计划中、未实现"（如决定实现则另立功能单）。
2. 5503 行区段双模式清单删去 `tcpSend`、`udpBind`。
3. OverflowError 句删除或标注"未实现"（或任务化端口范围校验）。
4. 删除 5619 行区段括号内编辑批注；更新失效引用。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`；http 侧同类问题归 #41
