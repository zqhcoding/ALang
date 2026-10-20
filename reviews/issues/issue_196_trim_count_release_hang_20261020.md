#196 — [gc/regression] benchmark/string/trim_count 挂起：f13f2aee 引入，release 100% 复现

- 类别：性能/挂起回归
- 风险：高（基准套件验证阶段被阻断；任何 trim/count 高频循环在 release 构建下疑似同样受影响）
- 日期：2026-10-20
- 状态：tofix（2026-10-20 红方修复 `6c0fa15a`，待蓝军验收）——真根因与「保守重试/互斥
  自旋」方向不同：f13f2aee 的双退役判定对 deferredFrees_ 做**逐 push 线性全扫**
  （pageMutex_ 持锁下），两轮 GC quorum 间容器 churn 退役数十万缓冲 → O(n²)。
  修复 = 以缓冲载荷内 retired 邮戳（qword）替代扫描，DeferFree O(1)、drain 时清戳；
  双退役取证 bust 语义保留。验证：trim_count 0.345s 完成（修复前 >120s 挂起）；
  pool-safepoint UT churn 每探针 7.7s/6.0s → 0.55s/0.64s（同一根因也是本会话
  门禁 ut/safepoint_pool 超时红的原因）。详见 tofix_issue_196.md。

## 观察到的行为

`benchmark/string/trim_count.al`（1M 次 `s.trim()` + `s.count("hello")` 循环）
在 release 构建下无限挂起（>120s 无输出、无 CPU 完成迹象），同一构建上其余
35+ 条基准（含 string/char_at、concat、find、replace 等）全部通过且单条
~6ms。Debug+ASan 构建下未单独复现（套件未跑完，不排除同问题）。

## 二分（release 构建，`--bytecode-cache=disable`，timeout 60s）

| 提交 | 结果 |
|---|---|
| 88652815 fix(gc): trace class-init var snapshots as mark roots | 通过（输出 32000000，exit 0） |
| **f13f2aee fix(gc): abort with forensics on double-retired slab buffers** | **挂起（exit 124）** |
| 333c3221 fix(vm): own attr values before the stack assign frees the receiver（HEAD） | 挂起（exit 124） |

 channelSelect 会合化改动（工作区）与该挂起无关：stash 前后结果一致。

## 复现命令

```sh
bash build.sh    # release
timeout 60 output/bin/al --bytecode-cache=disable benchmark/string/trim_count.al
# 预期 ~1-3s 输出 32000000；当前挂起
```

## 根因方向

f13f2aee 的双重退役取证路径（slab free-push 环 / mprotect 只读陷阱 /
ref-ring 记录）在 1M 次字符串分配循环中触发误报或自旋——嫌疑集中在
free-push 记录与分配热路径的互斥，或双退役判定的保守重试。建议在该提交
的取证代码上做二分插桩，配合 `AL_SWEEPLIVE_ECHO`/slab 统计观察循环内的
slab 操作序列。

## 影响

- 基准套件（benchmark/run.sh）验证阶段在 trim_count 处永久阻塞，
  任何依赖它的无回归门槛当前不可用。
- channelSelect 会合化提交的基准门槛因此以 select 专属 churn 测试
  （test_co_channel_select_churn_scaled 等，三模式通过）替代佐证。

## 第二复现：atui ut_event 收集器 wedge（同一引入提交）

atui 套件的 `tests/ut/ut_event.al`（事件层 UT，含 dispatcher/keymap 分配
churn）在 release 构建下 wedge：watchdog 先报 "heartbeat stale during
in-flight GC collect - collector is advancing, hold applies"（推进 30s+），
随后 "GC collect made no progress for 120500 ms - wedged collector" →
abort。**与 channelSelect 会合化（747cefbb）无关**：

| alang 构建 | ut_event 结果 |
|---|---|
| 333c3221（会合化提交之前） | wedge（watchdog abort，exit 124） |
| 747cefbb（会合化提交之后） | wedge（同一模式） |

与 trim_count 挂起同属 f13f2aee 引入的 slab/收集器问题家族，建议同一
施工面修复。atui 侧 `e2e_code_editor_wheel.al` 的两处断言失败同时段
出现（atui HEAD 454571c 的事件层/编辑器提交面），未归因于本仓库改动。
