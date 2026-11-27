#195 — [event-loop/stdio] TUI 空闲态 100% CPU：kqueue 孤儿过滤器 + stdout 电平触发自旋 + 现场诊断输出洪泛

- 类别：VM / 事件循环与 stdout 停车路径（下游 atui 应用与 e2e 驱动普遍受累）
- 风险：高（每个带事件循环的 ALang 程序，空闲时即占满一个 CPU 核）
- 日期：2026-10-20
- **状态**: resolved（2026-11-07 审计方验收通过：eventloop 聚焦套件 25/25 ×4 全绿；kqueue 孤儿删除 + stdout 零进展退避验证记录复核成立）


## 观测行为（实测）

htop 中全部 ALang 下游程序（tide/main.al、e2e 驱动、FA main.al）空闲态即
~102% CPU（单核打满），其中 FA 实例连续 22 分钟。纯 `time.sleep` 标本仅
1% CPU。这说明基础运行时无自旋，问题集中在事件循环/stdout 路径。

最小复现：pty 拉起 `atui/bench/demo_chat.al`，驱动读完首帧后停止读取
（pty 背压），空闲窗口的 CPU ~100%（`ps -M` 修复后 0.0%）。

## 根因（三层叠加，均已按平台审计）

1. kqueue 孤儿过滤器（主要根因，贯穿整个进程生命周期）：`UnwatchFd` 将
   READ+WRITE 两个 `EV_DELETE` 合并在一个 kevent 调用里。kqueue 顺序应用
   change list，并在第一个失败处停止。stdout 只注册过 WRITE，READ 删除
   返回 ENOENT，导致 WRITE 的删除被跳过，而用户态 watcher 表项已擦除。此后内核
   电平触发 WRITE 过滤器持续就绪（tty 始终报告 data=1024 可写），事件派发到
   空表，形成纯丢弃循环，RunEventLoop 以 100% CPU 空转至进程退出。写者只要
   停车过一次并排空（任何一次 EAGAIN 恢复）即永久进入该状态。修复：每个
   delete 独立 kevent 调用（UnwatchFd 与 WatchFd REBIND 两处）。
2. stdout 零进展热自旋：写者 EAGAIN 停车后，在"报告可写但 write() 零进展"
   的 tty 上（pty 读端停摆时内核保留 line-discipline 低水位窗口），
   电平触发 WRITE 监视每次 poll 立即重触发回调。修复：
   `StdoutWritableCallback` 统计排空字节数，零进展时撤除监视并启动 25ms 一次性
   重试定时器（`StdoutWatchDismissForBackoff` / `StdoutBackoffRearmAndDrain`，
   注册路径在退避期跳过重挂）。
3. 现场诊断输出洪泛（放大因素）：对象在 marked/unmarked 间跨轮振荡导致每轮
   重新首 grace，`EmitVictimRefHistory` 对每个受害者做环回放 + snprintf，
   ~30K 行/s 打进 stderr/pty（14 秒 2.9MB），既占 sweep 时间又灌满 pty 缓冲。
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

- ~~`IntrinsicChannelSelect` 的停车为 5ms 轮询 + 全量重扫~~ **已解决（会合化）**：
  select 停车改为向各 case channel 注册等待者（rendezvous），完成方直接交接并
  CoroUnblock；无 deadline 不再挂任何定时器（全睡态由 quiescent-pump watchdog 上报），
  deadline 按真实剩余时间挂一个定时器。行为与提交协议见 SPEC §13.12 与
  `lang/c/vm/channel_notes.h`。
- ~~e2e 驱动的 `ReadUntil` 对 `p.read` 忙轮询~~：实测 `p.read` 首参为超时毫秒
  （默认 1000ms），安静期本就是阻塞读、无空闲自旋；真正的开销是活跃输出期每 chunk
  对累积串的全量 `contains` 重扫（O(n²)），在 atui 仓库的 harness/驱动侧收窄为
  尾窗扫描解决（atui 仓提交）。

## 验证

- 修复前：探针空闲窗口的 CPU 89-100%（ps -M 单线程满载），EVDBG 显示
  `ident=1 filter=-2 data=1024` 每 poll 立即返回（14 秒 158 万行）。
- 修复后：同场景子进程总 CPU 0.29s / 14s（ps -M 全线程 ≤0.6%），EVDBG
  仅剩 250ms 空闲轮询与 25ms 退避定时器（3784 行）。
- 吞吐健全性：20 万行 stdout 输出至读取消费方 1.32s 完成（退避无误伤）。
- 现场诊断输出：默认配置从 ~215K 行/14s 降至 ~2.3K 行（echo 预算内）。
- 聚焦套件（coroutine+gc+ut，3 轮）：216/219、194/197、161/163 通过，失败
  均为已知既有项（shared_object_race / wait_chain_native_stack /
  mem_suite FAIL_LEAK 家族，见 issue_191 一系列工单）。

## 复现命令

```sh
# pty 拉起任意 atui 应用，读首帧后停止读取制造背压
# 修复前：空闲窗 CPU ~100%（EvDbg 可见 ident=1 filter=-2 连发）
AL_EV_DBG=1 output/bin/al <atui-app-entry.al>   # 在 pty 下运行
```
