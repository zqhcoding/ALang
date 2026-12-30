# 554 — [socket/低] Linux 并行负载下对本地 listener 的连接偶发瞬态失败

- **分类**: 原生模块（socket 连接路径 / 负载鲁棒性）
- **风险**: 低（瞬态、有界重试可恢复；本地 listener 恒健康）
- **日期**: 2026-12-23
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-26 开发方根因定位并修复完成，待审计方验收；根因与修复记录见
  `reviews/issues/tofix_issue_554.md`）

## 现象（实测，Linux x86_64 构建主机）

`tests/coroutine/test_co_socket_close_wake_race.al` 对自身 listener（127.0.0.1，
listen(SOMAXCONN)，从不 accept）连续 160 轮 connect+close 竞争，在 Forced-Parallel 与
Stress 轮偶发 connect 抛 `ConnectionError: socket connection error`（主轮与 Single-Worker
轮零失败）：

- 2026-12-22 轮（f60f207c1）：Stress 单次失败。
- 2026-12-23 轮（5aa07f2ab）：主轮 + Stress 两轮失败。
- 2026-12-23 轮（308a39020，void 重试版守卫）：Forced-Parallel + Stress 两轮失败——重试
  未生效，因为失败形态是**抛异常**而非返回 void，void-only 重试不触发。
- 对照探针（同 listener 形态、160 次纯顺序 connect，无协程竞争，stress 环境相同）：
  零失败。

## 已排除

- listener backlog 耗尽：listen 用 SOMAXCONN，且纯顺序 connect 探针 160 次全过。
- socket 模块 connect 路径本身：无协程竞争时负载下零失败。
- 修复后守卫的断言力：重试护栏只吸收连接瞬态，close-vs-recv 竞争契约每轮照常行使。

## 根因方向

连接协程与 reader/closer 协程在并行/压力调度下交错时，connect 的 park-唤醒链偶发失败
（watcher 摘除与唤醒竞争、或 2s 预算被调度拉长）。需要下次在 Linux 主机上以
`AL_CO_SCHED_STRESS=on AL_CO_MN=2` 插桩 connect 的失败分支（errno/超时分类）定位。

## 复现命令（Linux 构建主机）

```
cd <checkout>
AL_CO_SCHED_STRESS=on AL_CO_MN=2 output/bin/al tests/coroutine/test_co_socket_close_wake_race.al
# 多次运行；守卫现以 5 次有界重试吸收瞬态，仍失败即为真实缺陷窗口
```

重试护栏（2026-12-23 落库）使该单转为观察项：护栏吸收瞬态后守卫不再因此翻红；若护栏
内仍出现 5 连败，即为真实连接缺陷窗口，届时按插桩取证升级。

## 升级取证（2026-12-23，718d51f82 Linux 验证轮）

重试护栏（5 次捕获异常的有界重试）在 718d51f82 的 Linux 全量轮出现首次 5 连败：3 个运行
模式轮中 2 轮 `assert(conn != void, "connect failed")`（守卫第 79 行），1 轮全绿——非确定性，
与既有瞬态画像一致。按单内计划进入升级插桩阶段：下次复现需记录 5 次尝试各自的失败形态
（异常类型与文案 / void 返回）与耗时分布，再定位瞬态来源（backlog / 调度压力 / 端口复用
窗口）。同轮另有两个挂死测试（#559，上游批次）消耗宿主时间线，与本案无涉。

## 升级取证（2026-12-24，a764056c1 Linux 全量轮）

主轮再次 5 连败判负（第 79 行同一断言），其余三个模式轮全绿。套件外直跑 5 次全过（主机
空闲），负载相关画像不变。本轮宿主另有两个遗留轮询进程（此前会话的挂死残留，约一个核心的
12%）作为背景负载。

## 升级取证（2026-12-25，a46b1f375 发布验证轮——失败形态更新为瞬时 void）

发布打包验证轮（Linux x86_64 全量）在 Forced-Parallel 与 Stress 轮判负同一断言。套件外
定点测量：`AL_CO_MN=2` 循环直跑守卫 30 次，19 次失败（约 63%，显著高于此前画像）。

插桩副本（守卫的等价拷贝，catch 分支记录异常类型/文案/耗时，dist 下临时探针，不入库）产出
决定性分类：

- 失败形态**全部是 tcpConnect 无异常瞬时返回 void**，不是抛异常。5 次重试全为 void 时守卫
  判负。异常分支（`ConnectionError` 等）记录数为零。
- void 返回的耗时约 0.2ms（0.0002s 量级），远小于 2.0s connect 超时预算——不是超时路径，
  是 connect 的 park 边界**未真正挂起即返回**。
- 失败成簇：连续数轮全 5 次失败后自行恢复（观测簇 r=61-63、r=71-72、r=1），簇间数百轮零失败；
  10 次插桩直跑 3 次失败，其余全绿。
- mac（arm64，同一树 a46b1f375）同模式对照 10 次直跑全部通过——失败不跨平台。

代码面上，`SocketTcpConnect` 的 park 之后无条件 `return api->MakeVoid(api)`（modules/socket/
socket_adapter.cc 尾部）：park 拒绝或未完成挂起时该出口即瞬时 void，与"watcher 摘除与唤醒竞争"
的原方向一致，且把嫌疑收敛到 FP 模式下 park 边界的拒绝/误返回。下一步按
`docs/agents/co_mn_debugging.md` 在 Linux 主机对 SocketPark 的拒绝分支与 FP 唤醒链插桩
（记录 resumed 标志与 park 拒绝原因），定位簇状瞬态的调度交错点。

## 根因定位（2026-12-26，a46b1f375 + 插桩，Linux 构建主机实测）

插桩直跑 30 次（AL_CO_MN=2，守卫等价直跑）21 次失败，失败轮的决定性痕迹推翻了
"瞬时 void 即 park 未挂起"的原方向：

- 失败轮的连接调用全部走了完整的 park→唤醒→resume 链，VM 侧挂起判定零落空
  （`ApiPark` 同步回退与 published-park 落空两类插桩计数均为零）。
- 失败形态是**真实的快速连接失败**：resume 分支读到 `handle=nil, connectError=3
  (SOCK_CONNECT_ERR_START), firstErrcode=0` → 抛 ConnectionError（errno 属性为 0）→
  守卫 catch → 重试 5 连败 → 断言判负。此前"无异常瞬时 void"的记录是守卫 catch 分支
  把 conn 置 void 后的观测假象。
- `AL_EV_DBG=1` 事件循环插桩给出失败链：`WatchFd EPOLL-FAIL fd=9 op=3 errno=2`（表
  说 fd 9 已挂 READ 监听、内核 epoll 注册已不存在）→ `SocketArmFdWatch` 返回 null →
  连接立即失败。同一 fd 号连续 5 次重试全部 MOD-ENOENT，簇状持续到该 fd 号被一次
  "经句柄层的完整关闭"清扫后才自愈——与"成簇、自行恢复"的画像一致。

根因是 socket 模块 fd 关闭路径的 check-then-act 竞争：`ctx->handle` 与 `ctx->fdHandle`
的读取/置空在 tcpClose、wrap finalize、connect 超时、事件错误分发、park 清理五类路径
间不是原子认领。recv 数据路径不清 watch（handle 与 watch 留挂），recv 恢复路径重挂
READ；当 tcpClose 的 `fdHandle.exchange` 落在恢复路径的 Close(old) 与 Arm(new) 之间，
tcpClose 漏关新 watch，随后 `RawTcpClose` 关闭 fd——内核按 close 自动注销注册，监听
表（event loop 的 watchers 与句柄层 g_loopFdWatches）残留陈旧条目。该 fd 号之后被新
socket 复用时，注册走 MOD → ENOENT 拒绝，且失败路径把陈旧条目原样放回（restore 路径
假设"内核恢复了旧注册"对 ENOENT 不成立），簇状失败就此延续。单 worker 串行化了两线
程交错，所以主轮与 Single-Worker 轮零失败；macOS kqueue 的 rebind 先删过滤器后 ADD，
对同一分歧自愈，所以失败不跨平台。

## 修复（2026-12-26）

- socket 模块（`socket_context.h`、`socket_adapter.cc`）：`SocketContext` 新增
  `closed` 原子认领旗标；全部 raw-close 路径经 `SocketCtxCloseFd` 认领式关闭
  （exchange 0→1 后才关 fd 与句柄），消灭双 close 与迟到 close 落到复用 fd 号的形态；
  全部 re-arm 位点（tcpRecv/tcpRecvBytes/udpRecvFrom/tcpAccept 重挂、connect 完成的
  READ 重挂）加 `SocketRevertArmIfClosed` 后置复查，认领落在 arm 窗口内时回退新挂的
  watch，不再产生陈旧表条目；ENOMEM 分支不再置空 handle 孤儿化 fd。
- 事件循环（`event_loop.cc`）：epoll 注册的表-内核分歧自愈——MOD 失败 ENOENT 重试
  ADD、ADD 失败 EEXIST 重试 MOD，健康 fd 不再被陈旧一侧永久拒绝（同时消除 perpetuation）。
- 契约加固（`socket_adapter.cc`）：`tcpConnect`/`dnsResolve` 在 park 同步回退（无协程
  上下文）时取消异步操作并抛 OSError，替代静默 void 返回（禁止静默失败返回契约；
  嵌套原生拒绝的 pending error 保持原样由调用边界抛出）。
- 诊断：`WatchFd` 的 epoll 失败分支在 `AL_EV_DBG=1` 下打印 op/errno/表大小（与 kqueue
  路径既有诊断对称）。

## 验证（2026-12-26，Linux 构建主机 + macOS arm64，同一树）

- Linux FP 直跑守卫 30+30+100 共 160 轮全过（修复前同法 30 轮 21 败）；Stress 直跑
  （AL_CO_SCHED_STRESS=on AL_CO_MN=2）30 轮全过。
- macOS FP 直跑 5 轮 + Stress 1 轮全过；ASan 构建（-A）FP 直跑 3 轮全过。
- 聚焦回归 `--only coroutine,socket`（含全部模式轮）mac 与 Linux 全绿；ASan 同聚焦轮
  全绿；SPEC socket 章节（4 项）mac 与 Linux FP 直跑全过。
- Windows 与全量平台轮以修复后验证轮为准。
