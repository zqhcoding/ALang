# Issue #430: [coro·测试守卫] burst spawn 4 个 sleep 协程的"唤醒丢失"定性为守卫侧非原子计数器竞态（运行时唤醒零丢失）

- **分类**: coroutine / 测试守卫（立案时误判为调度器唤醒交接缺陷）
- **风险**: 高（曾以确定性可复现形态阻塞依赖 M:N 轮稳定性的守卫收尾；定性后降级为测试脚本缺陷）
- **日期**: 2026-12-03 立案；2026-12-04 定性解决
- **状态**: resolved（COROTRACE 全链路证据 + 无竞态对照实验）

## 原始现象（立案时）

最小复现（无配额、无 channel、无信号参与）：

```
done = [0]
i = 0
while i < 4 {
    h = co function() { time.sleep(0.15); done[0] = done[0] + 1 }
    i = i + 1
}
# 5s 轮询窗内 done[0] 稳定落在 1..3，且跨运行抖动
```

连续 5 次运行 `done=1,1,1,2,2`；同脚本在配额守卫（`tests/coroutine/test_co_quota_family.al`）中
表现为 `done=2`。模式相关性：AL_CO_MN=0（单执行器）三次运行恒 4/4；MN=1/2/4 下 done=1..4 随机丢。
AL_EV_DBG 显示 4 个 150ms 定时器全部到达，无 "no TimerEntry / wakeup LOST" 日志。

## 定性过程（2026-12-04）

COROTRACE 全链路轨迹（`AL_CO_TRACE=1`）在 done=2/3 的失败轮次中对 4 个 sleeper 逐一核对：

- unblock=1 / enqueue=1 / worker-run=1 / finish-coro=1 —— 每个协程的定时器唤醒、调度器
  认领与完成全部送达（含 done=2 的轮次：四个 finish-coro 全部出现）。
- "丢失"发生在 `done[0] = done[0] + 1` 共享计数器本身：四个并行 worker 上执行
  load→add→store 的非原子读-改-写，竞态更新对丢失（读到的都是旧值，写回互相覆盖）。

无竞态对照实验（四个独立字面量协程各写自己的槽位 `slots[i] = true`，主协程逐句柄
`wait()` 后统计）：10/10 轮 `completed=4`，零丢失。

SPEC §14.5 明文承诺：`counter = counter + 1` 的"读-改-写"复合操作并非原子，并发协程
执行时最终值可能小于期望（非确定值）；跨协程共享可变状态必须用 channel/atomic/mutex。
立案复现脚本与配额守卫同踩此坑。MN=0 单执行器全程串行故恒 4/4，MN≥1 并行后竞态显形——
立案时的"模式相关性"数据恰是该竞态的指纹，而非唤醒交接缺陷的指纹（真正的唤醒丢失不会
在单执行器下恰好免疫、且在完成轨迹上留下 finish-coro 缺口）。

## 解决

- `tests/coroutine/test_co_quota_family.al` 改逐句柄 `wait(10000)`（超时抛 TimeoutError
  即守卫失败），共享计数器只保留单写者场景（主协程轮询读取，无并发写）；天花板探针
  的计数断言随之修正（被拒 spawn 不产生副作用）。
- 移除守卫的 `AL_CO_MAXPROCS=1` .env 钉：定性后不再需要，守卫在默认 / MN=0 / MN=2 /
  stress 四轮全绿。
- 立案时的次级疑点（事件循环 250ms 空闲扫未恢复丢失的 one-shot）随之失效——不存在
  one-shot 丢失。

## 备注

- 票号 430：立案时误用 421（与 2026-12-01 的 socket listener 票撞号），改号归位。
- 教训入档：并发守卫的完成判定必须逐句柄 wait 或各自独立槽位；共享计数器轮询在 M:N
  轮是竞态读数，不是调度器信号（SPEC §14.5）。
