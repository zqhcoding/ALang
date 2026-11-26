# 147 — [runtime/观测性] 协程未观察 fault（运行期错误）被静默丢弃：控制台零输出，watchdog dump 只见受害者不见真凶

- **分类**: VM 运行时（协程 fault 上报 × watchdog dump 覆盖面）
- **风险**: 中高（挂死本身已由 quiescent（静默期）检查提供保底防护、可以观测到，但
  "为何挂死"对用户不可见：dump 把 sender-fault 死锁伪装成纯逻辑死锁，误导排查方向）
- **日期**: 2026-10-08
- **状态**: resolved（2026-10-10 蓝军验收通过（watchdog 守卫 ×2 轮绿 + 全量套件绿）；原记录 2026-10-08 fix 63f57a9d 先红后绿验证）

## 现象（实测，Windows 11，master ea737282，净化环境）

worker 协程执行 `names[i * 3]`（i 步进越过 2 元素数组末尾）触发越界 fault，后续 `out.send`
永不执行；主协程 park（挂起等待）在 `out.recv()` 上。30 秒后 watchdog abort。三个观测点：

1. **fault 即时上报缺失**。`AL_CO_TRACE=1` 下可见
   `finish-coro ... faulted=1 msg=unhandled exception in coroutine: list index out of bounds: 9`
   （trace 也显示 `dispatch-catch UNHANDLED`、`fault-class -> sliceNoObserver return`），
   但常规运行（stdout+stderr 全量重定向）中这一行完全不出现。没有观察者的协程
   fault 只写入 resultType 元数据与内部 trace，对用户完全静默。
2. **watchdog dump 只含 readyQueue_ 协程**。`=== Coroutine State ===` 仅有主协程
   （WAITING，park 在 recv 行，`Coroutines in readyQueue_: 1`）；已 fault 的 worker
   （state=DONE）在 dump 的任何一节都不出现。用户从 dump 读到的完整故事是
   "主协程等 channel、worker 空闲、循环无事可做"，与 sender 健在只是没发的纯逻辑
   死锁完全同形，真正的肇事者（fault 发生位置 file:line）不可见。
3. **顶层对照基准**。同样的越界写在顶层（非协程）立即得到
   `tmp\probe_fault_top.al:5:11: IndexError: list index out of bounds: 9` + 源行 +
   脱字号，exit 1。协程路径缺少同样的输出出口。

## 影响

- sender-fault 型死锁（如 signal-park 载体中任一 worker 静默 fault）的 dump 会把
  用户引向 channel/调度器方向，而非一行越界代码。
- 长跑守护脚本中，任何无观察者的协程 fault 都会静默丢失功能，只能靠下游症状倒查原因。

## 根因方向

1. finish-coro 对无观察者 fault 的分支：默认向 stderr 输出一行告警（协程身份 +
   fault 消息 + fault 发生位置 file:line），格式对齐顶层报错。
2. watchdog dump 增加已结束协程摘要：faulted 计数、各自消息与 fault 位置
   （至少保留最近若干条 fault 的环形记录供 dump 引用）。
3. dump 中主协程的 park 等待目标（channel waiter 关系）如能列出，可直接指出
   "在等谁"，sender 缺席一目了然。

## 复现

```powershell
# 最小形态（探针已随排查删除）：worker 协程内数组越界 fault 后不 send，
# 主协程 out.recv()；AL_CO_MN=1 + AL_CO_MAXPROCS=4 净化环境直跑。
# 预期（缺陷态）：fault 时刻控制台零输出；30 秒 watchdog dump 中只有 park 的
# 主协程，faulted worker 无踪迹。对照：同越界写在顶层立即输出完整 IndexError 报文。
```

## 关联

- 排查过程记录在 signal-park 泵归属单（2026-10-07，已 resolved）的最小探针形态里；
  本单是它遗留的观测性缺口，与调度正确性无关（probe 修复越界后立即 PASS）。

## 解决与验证（2026-10-08，fix 63f57a9d）

按"先红后绿"流程修复，看护用例 `tests/watchdog/test_watchdog_fault_unobserved_visible.al`
（worker 越界 fault 后不 send，主协程 park 在 rendezvous recv；watchdog 1 秒 abort）：

- **红**（修复前 master）：用例 FAIL，控制台零 fault 输出，dump 无任何 fault 痕迹。
- **绿**（fix 后）：两个观测缺口同时闭合——
  1. `VM::MarkUnobservedFault` 在标记的同时打印与顶层格式一致的报错行
     （`<file>:<line>:<col>: IndexError: unhandled exception in coroutine: list index out of bounds: 9`），
     fault 发生位置（源行 12 `x = names[9]`）立即可见。无论进程后续恢复（观察者迟到
     接管）还是被 watchdog abort，该行都存在。
  2. watchdog dump 新增 `=== Unobserved Coroutine Faults ===` 小节（计数、类别、消息、
     fault 发生位置 file:line:col），由 `VM::FormatUnobservedFaults` 读取，用互斥锁保护
     sysmon 线程的并发快照。
- 回归：`--only watchdog,coroutine,gc` 三轮共 517 次执行，除既有 flake（偶发失败）外
  全绿（`test_co_waitall_worker_park_observer` single-worker 失败经 stash A/B 对照
  （收起本修复后在干净 HEAD 上跑同一用例）证实与本修复无关：干净 HEAD 二进制同样 3/3 失败；
  `intrinsic_io` 为已知既有失败）。watchdog 类别 5/5 两轮全 PASS。

根因方向第 3 点（dump 列出主协程 park 的等待目标）属增强项，不在本单修复范围，
后续可另立一个观测性小单。
