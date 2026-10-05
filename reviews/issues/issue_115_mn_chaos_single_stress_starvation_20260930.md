# Issue #115 — [协程/中·既有] 单 worker + stress 组合：共享 dict RMW 丢更新 + worker 提前异常死亡（计数冻结）

- **分类**: 协程运行时（单 worker 模块变量/共享容器同步 × stress 切片）
- **风险**: **中**（2026-10-01 复核升级：非单纯测试地板失守的活性问题——单线程语义下的**正确性损坏**；默认门禁三轮〔并行/单worker/stress〕不覆盖该组合，均全绿不受影响）
- **日期**: 2026-09-30
- **状态**: resolved（2026-10-02 蓝军验收通过：反转论证严格复核成立——单 worker 单线程 ≠ 跨协程指令级顺序，stress 微切片下共享 RMW 丢更新属 Go 式合法语义，原「顺序语义损坏」定性作废；探针独立复跑 3×0/5；`tofix_issue_115_resolved.md`）

## 现象

`AL_CO_MAXPROCS=1 AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_mn_chaos.al`
约 40% 概率 `FAIL: allocation churn did not run: {a: 15, b: 18~20, c: 40}`：

- 失败轮 worker 组总推进量恒定卡死在 {a≈15, b≈18-20, c=40}（跨四个构建**快照完全一致**，
  疑似全部 worker 在同型调度点集体滞留——候选：`fan.send` 会合阻塞 / sleep 停泊在放大
  单 worker 泵下的唤醒丢失）；
- 通过轮计数健康（53-56 / 90-97 / 620-640，地板 a+b>=6、c>=100）；
- c 地板 40/100 为唯一失守项（a+b=33 远超 6）。

## A/B 定界（均 AL_CO_MAXPROCS=1 AL_CO_SCHED_STRESS=on ×5）

| 构建 | 失败 |
|---|---|
| `804e19fb`（阶段 7.5 审计基线，2026-09-28） | 2/5 |
| `35aa2918^`（59e4a74a，#109 修复前） | 3/5 |
| `61e0880c`（#111 楔死修复前） | 4/5 |
| 当前（48228524..） | 4/5 |

各代失败率同量级 → 非任何修复批次引入，属单 worker+stress 组合的长期抖动面（阶段 7.5
审计 6 模式矩阵当期未命中）。与 #105（单 worker 路径 select 撕除/spawn 链缺口）同族，
建议随单 worker 专项一并处置。

## 复现

```bash
AL_CO_MAXPROCS=1 AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_mn_chaos.al
# ~40% rc=1（固定种子 20260922，失败由调度放大决定，非输入随机）
```

## 复现用例

- **驱动**（2026-10-05 整改移除）：原
  `tests/coroutine/scheduler_probes/probe_chaos_single_stress.al` —— 环境内钉
  `AL_CO_MAXPROCS=1 + AL_CO_SCHED_STRESS=on`，循环跑 mn_chaos 5 次并捕获卡死计数快照。
  2026-10-01 实测 4/5 复现（快照 {15,20,40} 与立案时一致）。单 worker 专项修复后须 0/5。
  套件不收集探针且结案验证已闭环（见下），随测试卫生批次移除；等价验证 =
  `AL_CO_MAXPROCS=1 AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_mn_chaos.al`。
- **单发**：`AL_CO_MAXPROCS=1 AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_mn_chaos.al`

## 2026-10-01 复核取证（现象重新定性）

用 main 侧探针（worker 代码与原测试逐字节一致，零扰动 worker 调度）+ 二进制级诊断（仅异常路径记录，
扰动极小）取得以下证据，**推翻「worker 组饥饿/唤醒丢失」的原始定性**：

1. **计数冻结 ≠ worker 滞留**：`doneWg.wait()` 正常返回（6 个 done() 全部到达），且 wait 返回后
   300ms + fan.close() + 100ms 计数快照逐字节不变——worker 已全部退出，不是被饿死。
2. **提前异常死亡**：诊断构建下 6/6 复现轮全部记录到 **6 组 throw+catch 对**（id=2..7 各自
   throw `chaos drill` 并被自己的 catch 捕获）——即全部 6 个 worker 在 i∈{0,17} 提前命中
   `op==5 && i%17==0` 分支而死。但共享 PRNG（同种子离线仿真 240 步）**无 ≥3 连续 5 段**、
   分布均匀（39/240），前 6 步为 [0,2,0,4,0,3]——六个 i 边界抽取全部落 5 在顺序语义下概率
   ~1e-6，**不可能用运气解释**：worker 实际抽到的 op 值与 PRNG 顺序语义不符（读取被污染或
   序列状态被丢失更新改写）。
3. **共享 dict RMW 丢更新（单线程下的硬证据）**：`bus["counters"]["b"] += 1` 与紧邻的
   `bus["log"].append(...)` 在同一分支原子执行，卡死轮实测 **b=20 而 loglen=26**——26 次 append
   只剩 20 次计数存储；`bus["faults"]` 同样丢增量（诊断轮 6 次 throw，终值 faults=1）。该 b<loglen
   背离在并行模式同样出现（b=52/loglen=55）——**并行下属合法竞态 RMW（Go 式共享态契约），但
   单 worker+stress 是单线程泵序执行，丢更新=顺序语义损坏**。
4. **默认门禁不受影响**：并行/单worker/stress 三轮（不含组合）本 issue 复核期间全绿
   （1056/1056 + 1042/1042 + 210/210）。
5. **观察者效应极强**：任何 worker 代码改动（加一行局部赋值）、main 侧加 `.result` 观察、
   AL_CO_TRACE、甚至二进制内 throw 路径加记录，都会改变复现率（50%↔100%↔0%）——竞窗在
   stress 微切片与切片边界同步的交互上。

## 根因方向（收窄后）

单 worker 运行时（`mnParallel_==false`，主线程 legacy 泵序调度）在 stress 微切片下的**切片边界
模块变量/共享容器同步**：RunCoroSlice 切片起始的 partner 拷贝（`coroVars[i]=mainVars[i]`）与
`syncedVarWrites_` 脏写回传（d7ec1d72 引入）对「经模块变量指针持有的共享 dict 的**条目级** RMW
（LoadGlobal→LoadSubscript×2→Add→LoadGlobal→LoadSubscript×2→StoreSubscript，无融合指令、
无 inline cache 参与字节码已核实）」存在丢失/重放窗口——slot 级拷贝理论上是同指针无害的，
污染必然来自更深层的帧快照/保存恢复路径（Frame.savedVars / 切片异常路径的变量快照回滚 /
Nxt 局部 `v` 的跨切片持久化）。修复需对 StoreSubscript(dict) 在单 worker+stress 下做逐指令
取证（记录 store 前后 dict 条目值与帧来源），建议独立专项处置（与 #105b 同域，历史已两次
部分修复）。

## 2026-10-02 蓝军审计复跑（open 定性维持）

- 复现驱动 `probe_chaos_single_stress.al` 单轮 5 次：**2/5 复现**（run 1、run 5 命中
  「allocation churn did not run」），与 2026-10-01 记录的 4/5 同量级波动（观察者效应
  在案，复现率随树内无关改动漂移）。
- 本轮审计批（`50045312`/`08c18fa9`/`c7d32c3f`/`f0f97dbb`/`bb81041e`）前后探针行为
  无变化；守卫矩阵（7 守卫 × 4 模式）与 `probe_double_run_hunt`（四模式 × 40 轮 0 命中）
  全绿——#115 仍为独立既有面，不随收口批次收敛。
- 状态维持 **open**，处置归单 worker 专项。
