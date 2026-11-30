# Issue #388: [socket·高] 挂死/UAF 家族（recvBytes 关闭不唤醒/connect 回调陈旧帧/echo 掐断/端口包装/SIGPIPE）

- **分类**: socket 模块（并发关闭与错误路径）
- **风险**: 高（跨协程 close 使 tcpRecvBytes 永久挂死；connect 后早到数据丢字节或 UAF；Linux 对端关闭后 send 直接杀死进程）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码确证 op 5 缺席唤醒列表；P1 批次）

## 家族清单

1. `tcpClose`/`udpClose` 唤醒列表只含 op 2/3/4（recv/accept/dns），挂起的 `tcpRecvBytes`（op 5）不唤醒：close 撤销 watcher 与定时器后该协程两路唤醒源全失 → 永久挂死。
2. `tcpConnect` 成功后读事件仍绑 connect 回调（保留连接方帧指针）：首Recv 前对端来数据/关闭时回调重入成功分支——连接协程在跑则 staged wake 混入下次 recv（返回 void 丢字节）；协程已结束则 CoroUnblock 读已释放帧（UAF）。
3. 默认 echo 服务 `SOCK_WRITE` 返回负值一律关连接（EAGAIN 也致命）、短写不缓冲丢尾：SPEC 承诺逐字节回显。
4. 端口全程无校验：IP 直连 70000 包装 4464、`localhost:70000` 误报 DnsError；`.peerPort` 显示原值。
5. Linux `tcpSend` 对 RST 后的写触发 SIGPIPE（无 SO_NOSIGPIPE、无忽略）：进程直接死亡（macOS 不受影响）。

## 修复方向

close 唤醒补 op 5；connect 完成后读事件重绑 recv 回调（或惰性武装对齐注释意图）；echo 写缓冲化 + EAGAIN 续传；端口 1-65535 校验；send 前设置 SO_NOSIGPIPE（Linux）。守卫：五形态（close 竞态矩阵、connect 后立即来数据、4MB 回显、端口负向、Linux 平台门控 SIGPIPE 用例）。
