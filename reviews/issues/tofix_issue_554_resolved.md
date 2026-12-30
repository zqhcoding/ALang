# tofix_issue_554 — Linux FP 模式 connect 簇状瞬态失败：fd 关闭竞争留下陈旧监听表条目（#554）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-26 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_554_linux_parallel_connect_transient_20261223.md`

## 根因（插桩实测，详见发现单的根因定位节）

失败不是 park 未挂起（VM 侧挂起判定插桩零落空），而是 `connect()` 起步后的
`SocketArmFdWatch` 注册被拒：监听表（event loop watchers + 句柄层 g_loopFdWatches）
残留着上一条连接 fd 的陈旧条目，新 socket 复用该 fd 号时注册走 MOD → 内核 ENOENT
拒绝 → 连接立即失败（cerr=3、ferr=0）→ 守卫 5 连败判负。陈旧条目的来源是 close 与
recv 恢复重挂的 check-then-act 竞争：tcpClose 的 `fdHandle.exchange` 落在恢复路径
Close(old) 与 Arm(new) 之间时漏关新 watch，随后的 RawTcpClose 让内核自动注销，表条目
残留；失败路径的 restore 又把陈旧条目放回，簇状失败延续到该 fd 号被完整关闭清扫。

## 修复内容

- `modules/socket/socket_context.h`：新增 `closed` 原子认领旗标。
- `modules/socket/socket_adapter.cc`：
  - `SocketCtxCloseFd` 认领式关闭（exchange 0→1 后关 fd 与句柄），替换全部五类
    raw-close 位点（tcpClose、tcp/udp finalize、connect 超时、事件错误分发、EOF/错误
    读分发、park abandon、arm 失败、listener 清理、udpClose）——消灭双 close 与迟到
    close 命中复用 fd 号的形态。
  - `SocketRevertArmIfClosed` 后置复查挂在全部 re-arm 位点（tcpRecv、tcpRecvBytes、
    udpRecvFrom、tcpAccept、connect 完成的 READ 重挂），认领落在 arm 窗口内时回退新
    watch，不再产生陈旧表条目。
  - 读分发的 ENOMEM 分支不再置空 handle 孤儿化 fd，交常规关闭路径接管。
  - 契约加固：`tcpConnect`/`dnsResolve` 在 park 同步回退（无协程上下文）时取消异步
    操作并抛 OSError，替代静默 void（嵌套原生拒绝的 pending error 原样由边界抛出）。
- `lang/c/vm/event_loop.cc`：epoll 注册的表-内核分歧自愈——MOD-ENOENT 重试 ADD、
  ADD-EEXIST 重试 MOD；`AL_EV_DBG=1` 下失败分支打印 op/errno/表大小（与 kqueue 路径
  既有诊断对称）。

## 守卫

`tests/coroutine/test_co_socket_close_wake_race.al` 既有 160 轮 connect+close 竞争即
本缺陷的回归守卫：修复前 FP 直跑 30 轮 21 败、修复后 160 轮零败（见发现单验证节），
套件 FP/Stress 模式轮继续以每轮 160 次竞争行使该路径。

## 验证

Linux 构建主机（release）：FP 直跑 30+30+100 共 160 轮全过（修复前同法 21/30 败），
Stress 直跑 30 轮全过；聚焦回归 `--only coroutine,socket` 全绿；SPEC socket 章节
4 项 FP 直跑全过。macOS arm64：FP 直跑 5 轮 + Stress 1 轮全过；聚焦回归全绿；ASan
构建（-A）聚焦回归全绿 + FP 直跑 3 轮全过；SPEC socket 章节 4 项全过。Windows 与
全量平台轮以修复后验证轮为准。

## 审计方验收记录（2026-12-30）

守卫 `tests/coroutine/test_co_socket_close_wake_race.al` 在 Linux 构建主机上以强制并行模式连续三轮通过，macOS 上通过；认领式关闭与重挂复查的修复读码成立。
