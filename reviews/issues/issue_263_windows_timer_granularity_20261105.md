#263 — [rt/Windows·中] 事件循环定时器粒度 ~15.6ms：≤15ms 的毫秒定时全部晚触发（1ms select 循环把墙钟时间放大 16 倍）

- **类别**: 运行时（Windows 事件循环定时器 / 时间语义）
- **风险**: 中（Windows 主机上所有 sub-16ms 定时语义失真：`time.sleep(0.001)`、
  `channelSelect(_, 1)`、短超时 wait 全部按 ~15.6ms 解析。长时间运行的循环
  select/sleep 负载把墙钟时间放大 5-16 倍，可能耗尽套件 30s 预算；语义层违反
  SPEC「timeoutMs 毫秒」的承诺）
- **日期**: 2026-11-05
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（timeBeginPeriod 方案已落库，待 Windows 验证补记与审计方验收）

## 观测行为（实测，Windows 主机 vs macOS arm64 对照）

探针（100 次 1ms 空闲 `channelSelect([[ch,"recv"]], 1)`；随后 100 次
`time.sleep(0.001)`）：

| 路径 | Windows 主机| macOS arm64 |
|---|---|---|
| 100×1ms select | 1594ms（15.9ms/次） | 126ms（1.26ms/次） |
| 100×1ms sleep | 1593ms（15.9ms/次） | 126ms（1.26ms/次） |

select 与 sleep 的失真倍率相同，说明缺口在事件循环的定时器等待解析，
不是 select 路径特有的：Windows 默认系统定时器粒度 15.6ms（`GetSystemTimeAdjustment`/
waitable timer 默认分辨率），事件循环的 1ms 定时器等待被向上取整到下一粒度
边界。子毫秒与 1-15ms 的全部 deadline 晚触发最多 ~15ms。

下游效应（Windows 主机验证实测，#256 修复后 1ms 超时 select 从忙等轮询变为真正
park（挂起等待））：

- `test_co_channel_select_timeout_uaf.al`：12000 次迭代（含约 10000 次空 park），每次
  15.9ms，远超 120s 等待预算，最终 `pol.wait` 抛 TimeoutError；
- `test_co_forin_park_churn.al`：72.4s（30s 预算）；
- `test_gc_list_method_receiver_park_churn.al`：99.5s（90s 预算）。
  三个用例在快主机上均绿（macOS 0.03-18s），只是粒度放大，没有语义失败。

## 根因方向

事件循环的 Windows 等待路径未提升定时器分辨率。修复方向（按代价排序）：

1. `timeBeginPeriod(1)`（事件循环线程 init）/ `timeEndPeriod(1)`（shutdown），
   全局生效，进程存活期功耗略增；最简单，立即恢复毫秒语义；
2. Win10 2004+：`CreateWaitableTimerExW` +
   `CREATE_WAITABLE_TIMER_HIGH_RESOLUTION`（0x00000002）按需高分辨率，
   不影响全局，但需改事件循环等待句柄的创建方式，量测后方可实施；
3. 混合：仅当存在 ≤15ms 的活动定时器时临时提升粒度（复杂度最高，暂不推荐）。

## 复现命令

```bash
# Windows 主机（<checkout> = 仓库根；macOS 对照直接跑）
# 100 次 1ms select 空转 + 100 次 1ms sleep；Windows ≈ 1.6s/项，macOS ≈ 0.13s/项
# 探针 8 行（channel(1) + 循环 channelSelect(_,1) / time.sleep(0.001) 计时），
# 临时脚本不入树；本单表格即两次实测读数。
```

## 关联

- #256（`4dbc2fdd` select 注册窗截断修复）：修复后 1ms park 变为真实等待，本缺口
  第一次在套件预算层面暴露；工单内的测试计数重标定随本批完成。
- 涉及测试：`test_co_channel_select_timeout_uaf.al`、
  `test_co_forin_park_churn.al`、`test_gc_list_method_receiver_park_churn.al`
  （计数按跨平台真实 park 成本重标定，覆盖形态不变）。

## 复核（2026-12-07）

审计方复核：本机（macOS arm64）无法驱动 Windows 宿主症状面，状态无变化；随 Windows 实机验证批次一并处理。

## 2026-12-23 开发方修复记录

按业界通行做法（Chrome、ffmpeg 对 Windows 调度粒度的处理）在事件循环生命周期内把定时器
分辨率提升到 1ms：`RunEventLoop` 入口挂 `TimerResolutionGuard`（RAII，`timeBeginPeriod(1)`/
`timeEndPeriod(1)`，OS 按进程引用计数嵌套），`winmm.lib` 经 `#pragma comment` 链接。循环的
全部退出路径由析构覆盖；嵌套 `RunEventLoop` 由 OS 计数正确恢复。

评估记录：高精度可等待定时器（`CREATE_WAITABLE_TIMER_HIGH_RESOLUTION`，Win10 1803+）需要
改造 WSAPoll 的等待结构（超时改由定时器句柄等待提供），侵入面大；`timeBeginPeriod` 一行
RAII 即覆盖全部阻塞等待（WSAPoll 超时、Sleep、条件变量定时等待同受益），先落此方案。

验收：macOS 侧事件循环+coroutine 聚焦套件全绿（改动均在 `_WIN32` 分支内）。Windows 上
的定时器粒度测量与 15ms 以内定时用例随下一轮 Windows 验证补记。

状态改为 tofix：修复已落库，待 Windows 验证补记与审计方验收。
