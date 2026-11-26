# Issue #286 — [socket·resolved] 对端在服务端读取窗口内 reset 时 tcpRecvBytes 触发 malloc 双释放 abort（偶发 SIGBUS）

- **分类**: socket 模块 / 原生停车 IO 生命周期
- **风险**: **高**（整个 VM 进程 abort，服务循环连带死亡；aui 真实负载 web
  传输层 8 客户端风暴约 1/10 概率触发——真实浏览器对 `--web` 服务器的预连接
  在 accept 前关闭即可命中，属可用性级缺陷）
- **日期**: 2026-11-16（alang 检出 2026-11-15 以 `tofix_issue_100_open` 立单，
  关单时迁移至注册编号 #286——tofix 的 100 号已被 2026-09-28 批次
  recover() 编译期拒绝票占用）
- **状态**: resolved（2026-11-16 修复 `54491c21`：recvArmed 单次交付闸门
  覆盖 TCP/UDP 读事件与 manual tcpAccept 交付；详见
  `tofix_issue_286_resolved.md`）

## 现象（实测）

manual 监听器的服务循环内，对"客户端 connect → send → 立即 close（RST 落在
服务端读取窗口）"的连接执行 `socket.tcpRecvBytes(conn, 4096, timeout)` 时，
整个 VM 进程崩溃：

- 主形态 **SIGABRT（exit 134）**：libmalloc 报
  `BUG_IN_CLIENT_OF_LIBMALLOC_POINTER_BEING_FREED_WAS_NOT_ALLOCATED`，
  free 调用点始终为 `VM::InstCallMethod+0x2f48`（T7 worker，
  `InstCallMethod ← InstCallMethodImm ← RunCoroSlice ← MnWorkerLoop`）；
- 偶发第二形态 **SIGBUS（exit 138）**：`InstCallMethod+0x348c` wild
  dispatch（fault addr 0x60000000b），同一栈形；
- 崩溃时刻 vm frame 始终为服务函数内的 `tcpRecvBytes` 调用
  （repro 中 fn=Server 的 recv 调用点）。

证据实例：`/var/folders/.../alang_crash/` 内 9 份 dump
（2026-11-14 13:07-13:10 ×7：ut_web_isolation ×1 + test_recv_on_peer_reset ×6，
含 1 份 SIGBUS；2026-11-15 03:24 ×2）——free 调用点逐字节一致，单一缺陷。

## 环境

- 命令：`al tests/socket/test_recv_on_peer_reset.al`
  （release 构建，macOS arm64，`AL_MEM_DEBUG=0`）
- 复现文件：`tests/socket/test_recv_on_peer_reset.al`（80 客户端风暴，
  纯 stdlib；修复前最新二进制 6 跑 2-3 abort，本仓库已入库）

## 根因（ASan 确认：三端同一缓冲）

ASan 构建（`build.sh -A`）首跑即 `heap-use-after-free`，alloc/free/use 三端都命中：

- **alloc**: `OnTcpReadEvent`（T0 事件循环，socket_adapter.cc:645）——成功读
  35B，`malloc(n+1)` 后 `ctx->resultStr = data`，`CoroUnblock` 交付；
- **free**: 同函数 :683（T0）——同一 kqueue 批次内紧随其后的 EOF/RST 事件
  走 n==0 分支 `free(ctx->resultStr)`：客户端 send 后立即 close，第二个事件
  对**同一 parked recv** 二次进入；
- **use**: `SocketTcpRecvBytes` :1084 → `ApiMakeBytes`（T7 worker）——resume
  已捕获 resultStr 指针，`MakeBytes` 内 memcpy 读已释放缓冲。

三个叠加成因：

1. **交付无终态闸门**：成功读分支交付后不终结 wait 归属（不清 handle、
   不标终态），同批后续事件继续消费同一 ctx；
2. **非原子的指针读取**：resume 侧 capture → `ctx->resultStr = nullptr` 两步
   非原子，与事件循环 `free(ctx->resultStr)` 竞争——非 ASan 下 resume 稍后
   `free(同一指针)` 即 libmalloc "not allocated" abort（free 发生在
   InstCallMethod 内的原生方法调用中，与生产栈帧完全吻合），另有一份
   `strdup("")` 被 resume 的迟到置空孤儿化；
3. **二次 CoroUnblock**：第二事件在 resume 清 `langCoro` 前重入，对已
   mid-resume 的协程再次 unblock——SIGBUS 变体的来源。

## 修复（2026-11-16，`54491c21`）

`SocketContext` 增 `recvArmed` 单次交付闸门：TCP/UDP 读事件处理函数
（OnTcpReadEvent/OnUdpReadEvent）未 armed 即完全惰性（不读、不 free、
不 unblock、不关 fd）；交付点（成功读/EOF/错误/ENOMEM ×TCP，数据报/
错误/ENOMEM ×UDP）staged 后即失活；park 挂载点（tcpRecv/tcpRecvBytes/
udpRecvFrom）arm；超时/park cleanup/tcpClose/udpClose 路径对称清位。
manual tcpAccept 同款闸门——修复过程中 80 客户端风暴暴露的同根 accept 问题
（同批连接事件在 resume 清 langCoro 前二次交付 → resultInt 被覆盖（clobber） +
二次 unblock → resume 重入见全零 → "tcpAccept: accept did not complete"
OSError 中断服务循环）：交付分支加 armed 条件并在交付后清位，同批后续
连接落入 pending 队列（下次 tcpAccept 消费）。连接后预挂的读 watch 保持
未 armed：首个 recv 前的事件惰性，早期 EOF/RST 留在内核缓冲等首次读。

## 验收

- ASan 构建：`test_recv_on_peer_reset.al` **10/10 exit 0**（修复前同环境
  6 跑 3 abort，ASan 首跑即 UAF 报告）；
- release 构建：**10/10 exit 0**（served=80/80）；
- 聚焦套件 `--only socket` 四轮 **29/29 全绿**（error_types/连接超时/
  accept 往返/pending 队列/listener 关闭等 29 守卫无一回归）。
