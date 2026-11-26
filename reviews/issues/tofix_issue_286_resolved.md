# tofix_issue_286 — recv/accept 单次交付闸门：tcpRecvBytes 对端竞态双释放闭环

- **对应 issue**: `issue_286_tcp_recv_bytes_peer_reset_double_free_20261116.md`
- **状态**: resolved（2026-11-16）。复现守卫 `test_recv_on_peer_reset.al`
  在 ASan 构建 10/10、release 构建 10/10 全部 exit 0（修复前 6 跑 2-3 abort）；
  聚焦套件 `--only socket` 四轮 29/29 全绿
- **修复提交**: `54491c21` fix(socket): gate recv and accept delivery to one outcome per park
- **日期**: 2026-11-16（alang 检出 2026-11-15 立单为 `tofix_issue_100_open`，
  关单时迁移至 #286。tofix 的 100 号已被 2026-09-28 的 recover() 票占用）

## 根因（ASan 证明三端共用同一缓冲）

ASan 构建（`build.sh -A`，socket 模块同 flag）首跑即报
`heap-use-after-free`，alloc/free/use 三端都出现（修复前行号）：

- **alloc**: `OnTcpReadEvent` socket_adapter.cc:645（T0 事件循环）。成功读
  35B，`malloc(n+1)` 后 `ctx->resultStr = data`，`CoroUnblock` 交付；
- **free**: 同函数 :683（T0）。同一 kqueue 批次内紧随其后的 EOF/RST 事件走
  n==0 分支 `free(ctx->resultStr)`：客户端 send 后立即 close，第二个事件对
  同一个 parked recv 二次进入。成功读分支不终结 wait 归属：不清 handle、
  不标终态；
- **use**: `SocketTcpRecvBytes` :1084 → `ApiMakeBytes`（T7 worker）。resume
  已捕获 resultStr 指针，`MakeBytes` 内 memcpy 读已释放缓冲。

三个叠加的问题：

1. **交付后没有终态闸门**：成功读分支交付后，同批后续事件继续消费同一 ctx；
2. **两步交接不原子，指针被偷走**：resume 侧 capture → `ctx->resultStr = nullptr`
   两步非原子，与事件循环的 `free(ctx->resultStr)` 竞争。非 ASan 下 resume 稍后
   `free(同一指针)` 即触发 libmalloc "POINTER_BEING_FREED_WAS_NOT_ALLOCATED"
   abort（free 位于 InstCallMethod 内的原生方法调用中，与生产栈帧
   `InstCallMethod+0x2f48` 完全吻合）；另有一份 `strdup("")` 被 resume 的
   迟到置空变成孤儿；
3. **二次 CoroUnblock**：第二个事件在 resume 清 `langCoro` 之前重入，对已处于
   mid-resume 的协程再次 unblock。SIGBUS 变体（`InstCallMethod+0x348c`，
   fault addr 0x60000000b）即来源于此。

## 修复内容

**recvArmed 单次交付闸门**（`modules/socket/socket_context.h` +
`socket_adapter.cc`）：`SocketContext` 增加 `recvArmed`，calloc 零初始化，
即未 armed：

- `OnTcpReadEvent` / `OnUdpReadEvent`：cancelled 检查后先查闸门，未 armed
  的事件完全惰性（不读、不 free、不 unblock、不关 fd）。每个交付点
  staged 后即置 `recvArmed = 0`（TCP：heapBuf/data ENOMEM、成功读、EOF、
  读错误；UDP：数据报、recvfrom 错误、ENOMEM）；
- park 挂载点 arm：tcpRecv / tcpRecvBytes / udpRecvFrom 在 WatchFd 前置
  `recvArmed = 1`。一次 park 恰好对应一次交付，后续事件保持惰性，直到下次
  recv 重新挂载；
- 对称清位：OnSocketTimeout（op==2/3/4）、SocketRecvParkCleanup、
  tcpClose/udpClose 唤醒路径、accept/recvBytes resume 分支；
- 连接后预挂的读 watch（connect 成功路径）保持未 armed：首个 recv 之前的
  事件惰性，早期 EOF/RST 留在内核缓冲里等首次读。这一处理同时消灭了
  连接后早期 RST 对非 parked 协程做 CoroUnblock 的潜伏变体。

**accept 同款闸门**：修复后的一次 80 客户端并发冲击暴露了同一根因的 accept
问题：批量 accept 事件在 resume 清 langCoro 之前二次交付（`ctx->resultInt`
被覆写（clobber），加上二次 unblock，resume 重入时看到全零结果，抛出
"tcpAccept: accept did not complete" OSError，中断服务循环）。
`OnTcpAcceptEvent` 交付分支增加 armed 条件并在交付后清位；同批后续连接落入
pending 队列（由下次 tcpAccept 消费，该队列本就是为此设计）；accept park
挂载时 arm，超时/关闭/恢复路径对称清位。

## 验证

- ASan 构建：`test_recv_on_peer_reset.al` 10/10 exit 0（修复前同环境
  6 跑 3 abort；ASan 修复前首跑即 UAF 报告，修复后 10 跑零报告）；
- release 构建：10/10 exit 0（served=80/80，PASS: served without abort）；
- 聚焦套件 `--only socket` 四轮 29/29 全绿（error_types/连接超时/
  accept 往返/pending 队列/listener 关闭等 29 个守卫无一回归）。
