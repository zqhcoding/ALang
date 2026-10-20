#195 — [event-loop/stdio] TUI 空闲态 100% CPU：kqueue 孤儿过滤器 + stdout 电平触发自旋 + 取证发射洪泛

- 类别：VM / 事件循环与 stdout 停车路径（下游 atui 应用与 e2e 驱动普遍受累）
- 风险：高（每个带事件循环的 ALang 程序空闲即烧满一核）
- 日期：2026-10-20
- 状态：已修复（kqueue 孤儿删除 + stdout 零进展退避 + 取证发射预算）；channelSelect 5ms 轮询另立后续

## 观测行为（实测）

htop 中全部 ALang 下游程序（tide/main.al、e2e 驱动、FA main.al）空闲态即
~102% CPU（单核打满），其中 FA 实例连续 22 分钟。纯 `time.sleep` 标本仅
1% CPU——基础运行时无自旋，问题集中在事件循环/stdout 路径。

最小复现：pty 拉起 `atui/bench/demo_chat.al`，驱动读完首帧后停止读取
（pty 背压），空闲窗 CPU ~100%（`ps -M` 修复后 0.0%）。

## 根因（三层叠加，均已按平台审计）

1. **kqueue 孤儿过滤器（主犯，进程生命周期级）**：`UnwatchFd` 将
   READ+WRITE 两个 `EV_DELETE` 合并在一个 kevent 调用里。kqueue 顺序应用
   change list 并在第一个失败处停止——stdout 只注册过 WRITE，READ 删除
   ENOENT → **WRITE 删除被跳过**，而用户态 watcher 表项已擦除。此后内核
   电平触发 WRITE 过滤器持续就绪（tty 恒报 data=1024 可写），事件派发到
   空表 → 纯丢弃循环，RunEventLoop 以 100% CPU 空转至进程退出。写者只要
   停车过一次并排空（任何一次 EAGAIN 恢复）即永久进入该状态。修复：每个
   delete 独立 kevent 调用（UnwatchFd 与 WatchFd REBIND 两处）。
2. **stdout 零进展热自旋**：写者 EAGAIN 停车后，电平触发 WRITE 监视在
   "报告可写但 write() 零进展" 的 tty 上（pty 读端停摆时内核保留
   line-discipline 低水位窗口）每次 poll 立即重触发回调。修复：
   `StdoutWritableCallback` 统计排空字节数，零进展时撤除监视 + 25ms 一次性
   重试定时器（`StdoutWatchDismissForBackoff` / `StdoutBackoffRearmAndDrain`，
   注册路径在退避期跳过重挂）。
3. **取证发射洪泛（放大器）**：对象在 marked/unmarked 间跨轮振荡导致每轮
   重新首 grace，`EmitVictimRefHistory` 对每个受害者做环回放 + snprintf，
   ~30K 行/s 打进 stderr/pty（14 秒 2.9MB），既占 sweep 时间又灌满 pty。
   修复：发射预算与 `AL_SWEEPLIVE_ECHO` 对齐（默认 4 个受害者，独立递减
   计数），环数据本身仍全量保留供 dead-object bust 回放。

## 平台审计结论

- **Linux (epoll)**：`EPOLL_CTL_DEL` 单操作无孤儿；REBIND 走 `EPOLL_CTL_MOD`
  原子改集；`FireExpiredTimersInLoop` 直接读 timerfd 无零超时窃取；stdout
  停车为 POSIX 共享路径（退避修复覆盖）。无平台特定缺陷。
- **Windows (WSAPoll)**：poll 集合每轮由 watcher 表重建（无孤儿可能）；
  stdout 为阻塞写、无停车路径（类别 B 不存在）；超时全部有界（stdin 50ms
  上限、定时器按最近 deadline）。无平台特定缺陷。
- **macOS (kqueue)**：上述两处，已修。

## 遗留（另案）

- `IntrinsicChannelSelect` 的停车为 **5ms 轮询 + 全量重扫**（每 5ms 重建
  cases/parsed 并分配，无 rendezvous 注册——"Direct rendezvous participation
  is not implemented yet"）。空闲期每个 parked select 产生 ~200 次/秒的重扫
  与分配（采样中 worker 切片 ~26% 在 `IntrinsicChannelSelect`），是修复后
  剩余的空闲 CPU 来源之一。彻底修复 = select 停车时向各 case channel 注册
  等待者、由 send/recv 完成路径直接唤醒（rendezvous），定时器只兜 deadline。
  该改造位于 sync 层（191/194 崩溃家族正在施工），单独立项。
- e2e 驱动的 `ReadUntil` 对 `p.read` 忙轮询为测试基建模式（驱动自身烧
  CPU），建议改带超时的阻塞读。

## 验证

- 修复前：探针空闲窗 CPU 89-100%（ps -M 单线程满载），EVDBG 显示
  `ident=1 filter=-2 data=1024` 每 poll 立即返回（14 秒 158 万行）。
- 修复后：同场景子进程总 CPU 0.29s / 14s（ps -M 全线程 ≤0.6%），EVDBG
  仅剩 250ms 空闲轮询与 25ms 退避定时器（3784 行）。
- 吞吐健全性：20 万行 stdout 输出至读取消费方 1.32s 完成（退避无误伤）。
- 取证发射：默认配置从 ~215K 行/14s 降至 ~2.3K 行（echo 预算内）。
- 聚焦套件（coroutine+gc+ut，3 轮）：216/219、194/197、161/163 通过，失败
  均为已知既有项（shared_object_race / wait_chain_native_stack /
  mem_suite FAIL_LEAK 家族，见 issue_191 系）。

## 复现命令

```sh
# pty 拉起任意 atui 应用，读首帧后停止读取制造背压
# 修复前：空闲窗 CPU ~100%（EvDbg 可见 ident=1 filter=-2 连发）
AL_EV_DBG=1 output/bin/al <atui-app-entry.al>   # 在 pty 下运行
```
