# Issue #388: [socket·高] 挂死/UAF 家族（recvBytes 关闭不唤醒/connect 回调陈旧帧/echo 掐断/端口包装/SIGPIPE）

- **分类**: socket 模块（并发关闭与错误路径）
- **风险**: 高（跨协程 close 使 tcpRecvBytes 永久挂死；connect 后早到数据丢字节或 UAF；Linux 对端关闭后 send 直接杀死进程）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-03，提交 `9cd99485`；项 2 现有代码已闭合）

## 家族清单

1. `tcpClose`/`udpClose` 唤醒列表只含 op 2/3/4（recv/accept/dns），挂起的 `tcpRecvBytes`（op 5）不唤醒：close 撤销 watcher 与定时器后该协程两路唤醒源全失 → 永久挂死。
2. `tcpConnect` 成功后读事件仍绑 connect 回调（保留连接方帧指针）：首Recv 前对端来数据/关闭时回调重入成功分支——连接协程在跑则 staged wake 混入下次 recv（返回 void 丢字节）；协程已结束则 CoroUnblock 读已释放帧（UAF）。
3. 默认 echo 服务 `SOCK_WRITE` 返回负值一律关连接（EAGAIN 也致命）、短写不缓冲丢尾：SPEC 承诺逐字节回显。
4. 端口全程无校验：IP 直连 70000 包装 4464、`localhost:70000` 误报 DnsError；`.peerPort` 显示原值。
5. Linux `tcpSend` 对 RST 后的写触发 SIGPIPE（无 SO_NOSIGPIPE、无忽略）：进程直接死亡（macOS 不受影响）。

## 修复方向

close 唤醒补 op 5；connect 完成后读事件重绑 recv 回调（或惰性武装对齐注释意图）；echo 写缓冲化 + EAGAIN 续传；端口 1-65535 校验；send 前设置 SO_NOSIGPIPE（Linux）。守卫：五形态（close 竞态矩阵、connect 后立即来数据、4MB 回显、端口负向、Linux 平台门控 SIGPIPE 用例）。

## 修复记录（2026-12-03）

1. **close 唤醒补 op 5（项 1）**：`SocketTcpClose`/`udpClose` 唤醒列表补 `op == 5`（tcpRecvBytes）；恢复路径的 `kSockErrClosed` → ConnectionError 已有，直接复用。守卫：跨协程 close 唤醒驻留 recvBytes 断言 ConnectionError（5s 超时护栏）。
2. **connect 回调陈旧帧（项 2）**：读码发现当前代码已在连接完成时重绑 READ（`WatchFd(fd, READ, OnTcpReadEvent)`，WatchFd 按 fd 整体替换）且 `recvArmed=0` 惰性武装，早到数据留内核缓冲、首个 recv 读取——审计基线后的演进已闭合。守卫：立即发送/发送后关闭两形态 × 3 轮断言数据到达或干净 EOF，本地探针复现失败（无需修复，转 resolved 记录）。
3. **echo 掐断/短写丢尾（项 3）**：默认 echo 改会话化（fd + pending 尾缓冲）：短写/EAGAIN 缓冲续传（READ|WRITE 组合掩码，背压时持续读防 head-of-line 死锁，pending 256KB 上限），EOF 后冲尾再关，真实 socket 错误才关。守卫：4MB 回显逐字节相等 + 尾部 16 字节断言（旧码丢尾即失败）。
4. **端口校验（项 4）**：tcpConnect/udpSendTo 要求 [1, 65535]；tcpListen/udpBind 额外允许 0（既有临时端口契约，2 个既有测试依赖；SPEC 同步记录）。越界抛 TypeError，不再 htons 回绕。守卫：0/70000/-1 矩阵。
5. **SIGPIPE（项 5）**：Linux 下 SOCK_WRITE 改 `send(MSG_NOSIGNAL)`（raw 层与 adapter 层两份宏），udpSendto 同步；macOS 已有 SO_NOSIGPIPE 不变。守卫：对端关闭后连续 send 断言 BrokenPipeError/ConnectionResetError 且进程存活（Linux 平台判别）。

SPEC 同步（实现契约变更）：数值溢出约定行改为端口范围 TypeError；tcpListen port 行补 0=临时端口；tcpListen/udpBind 异常表补端口行；tcpConnect port 行补 1-65535；tcpListen host 行补 DnsError（#386 遗留漏改）。
测试备注：守卫第 3 段初版把 drain 读放在 `received` 初始化之前触发 NameError（模块级先赋值后用的正确行为误报），已修正声明位置——非编译器缺陷。
守卫：`tests/socket/test_socket_liveness_fidelity.al` 五段矩阵。回归 `--only socket` 全绿（首版 drain 引入的误报修复后复跑）。
