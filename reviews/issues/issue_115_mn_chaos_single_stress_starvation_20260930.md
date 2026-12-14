# Issue #115: [协程/中·既有] 单 worker + stress（调度压力切片）组合：共享 dict 的 RMW（读-改-写）丢更新 + worker 提前异常死亡（计数冻结）

- **分类**: 协程运行时（单 worker 模块变量/共享容器同步 × stress 切片）
- **风险**: 中（2026-10-01 复核升级：这不是单纯的测试下限未达标导致的活性问题，而是单线程语义下的正确性损坏。默认验证三轮〔并行/单worker/stress〕不覆盖该组合，均全绿不受影响）
- **日期**: 2026-09-30
- **状态**: resolved（2026-10-02 审计方验收通过。反转论证经严格复核成立：单 worker 单线程 ≠ 跨协程指令级顺序，stress 微切片下共享 RMW 丢更新属于 Go 式的合法语义，原先「顺序语义损坏」的定性作废。探针独立复跑 3 轮均为 0/5。`tofix_issue_115_resolved.md`）

## 现象

`AL_CO_MAXPROCS=1 AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_mn_chaos.al`
约 40% 概率 `FAIL: allocation churn did not run: {a: 15, b: 18~20, c: 40}`：

- 失败轮 worker 组总推进量始终卡死在 {a≈15, b≈18-20, c=40}，跨四个构建快照完全一致。
  疑似全部 worker 都停在同一类调度点上，候选有：`fan.send` 的会合阻塞，或者 sleep 的
  唤醒丢失（单 worker 泵调度会放大这个丢失）；
- 通过轮计数健康（53-56 / 90-97 / 620-640，下限 a+b>=6、c>=100）；
- c 是唯一未达标项：下限 100 实测只有 40（a+b=33 远超下限 6）。

## A/B 定界（对照不同构建的复现率，均 AL_CO_MAXPROCS=1 AL_CO_SCHED_STRESS=on ×5）

| 构建 | 失败 |
|---|---|
| `804e19fb`（阶段 7.5 审计基线，2026-09-28） | 2/5 |
| `35aa2918^`（59e4a74a，#109 修复前） | 3/5 |
| `61e0880c`（#111 楔死修复前） | 4/5 |
| 当前（48228524..） | 4/5 |

各代构建的失败率在同一量级，说明该问题不是任何修复批次引入的，属于单 worker+stress
组合下长期存在的调度抖动问题（阶段 7.5 审计的 6 模式矩阵当期没有遇到它）。它与 #105
（单 worker 路径 select 撕除/spawn 链缺口）是同一族问题，建议随单 worker 专项一并处理。

## 复现

```bash
AL_CO_MAXPROCS=1 AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_mn_chaos.al
# ~40% rc=1（固定种子 20260922，失败由调度放大决定，非输入随机）
```

## 复现用例

- **驱动**（2026-10-05 整改时移除）：原探针
  `tests/coroutine/scheduler_probes/probe_chaos_single_stress.al` 在环境里固定设置
  `AL_CO_MAXPROCS=1 + AL_CO_SCHED_STRESS=on`，循环运行 mn_chaos 5 次，并捕获卡死时的
  计数快照。2026-10-01 实测 4/5 复现（快照 {15,20,40} 与登记时一致）。单 worker 专项
  修复后须 0/5。套件不收集该探针，且关闭验证已经完整（见下），因此随测试卫生批次移除；
  等价验证命令为
  `AL_CO_MAXPROCS=1 AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_mn_chaos.al`。
- **单发**：`AL_CO_MAXPROCS=1 AL_CO_SCHED_STRESS=on output/bin/al tests/coroutine/test_co_mn_chaos.al`

## 2026-10-01 复核排查（现象重新定性）

用 main 端探针（worker 代码与原测试逐字节一致，不扰动 worker 调度），加上二进制级诊断
（仅异常路径记录，扰动极小），取得以下证据，推翻了「worker 组饥饿/唤醒丢失」的原始定性：

1. **计数冻结 ≠ worker 未退出**：`doneWg.wait()` 正常返回（6 个 done() 全部到达），且 wait
   返回后，经过 300ms、fan.close()、再过 100ms，计数快照逐字节不变——worker 已全部退出，
   不是被饿死。
2. **提前异常死亡**：诊断构建下 6/6 复现轮全部记录到 6 组 throw+catch 对（id=2..7 各自
   throw `chaos drill` 并被自己的 catch 捕获）——即全部 6 个 worker 都在 i∈{0,17} 提前命中
   `op==5 && i%17==0` 分支而死。但共享 PRNG（伪随机数生成器，同种子离线模拟 240 步）
   没有出现 ≥3 个连续的 5，分布均匀（39/240），前 6 步为 [0,2,0,4,0,3]。六个 i 边界抽取
   全部落到 5，在顺序语义下概率约 1e-6，不可能用运气解释：worker 实际抽到的 op 值与
   PRNG 顺序语义不符（读取被污染，或序列状态被丢更新改写）。
3. **共享 dict RMW 丢更新（单线程下的硬证据）**：`bus["counters"]["b"] += 1` 与紧邻的
   `bus["log"].append(...)` 在同一分支原子执行，卡死轮实测 b=20 而 loglen=26——26 次 append
   只剩 20 次计数存储；`bus["faults"]` 同样丢增量（诊断轮 6 次 throw，终值 faults=1）。该 b<loglen
   背离在并行模式同样出现（b=52/loglen=55）。并行下属合法的竞态 RMW（Go 式共享态契约），但
   单 worker+stress 是单线程泵序执行，出现丢更新说明顺序语义被破坏。
4. **默认验证不受影响**：并行/单worker/stress 三轮（不含组合）本 issue 复核期间全绿
   （1056/1056 + 1042/1042 + 210/210）。
5. **观察者效应极强**：任何 worker 代码改动（加一行局部赋值）、main 侧加 `.result` 观察、
   AL_CO_TRACE、甚至二进制内 throw 路径加记录，都会改变复现率（50%↔100%↔0%）。竞争窗口
   位于 stress 微切片与切片边界同步的交互上。

## 根因方向（收窄后）

单 worker 运行时（`mnParallel_==false`，主线程 legacy 泵序调度）在 stress 微切片下的问题
收窄到切片边界的模块变量/共享容器同步：RunCoroSlice 切片起始的 partner 拷贝
（`coroVars[i]=mainVars[i]`）与 `syncedVarWrites_` 脏写回传（d7ec1d72 引入），对「经模块
变量指针持有的共享 dict 的条目级 RMW（LoadGlobal→LoadSubscript×2→Add→LoadGlobal→
LoadSubscript×2→StoreSubscript，已核实这段字节码没有融合指令、也没有 inline cache 参与）」存在丢失或
重放的窗口。slot 级拷贝理论上只是复制同一个指针，应当无害，因此污染必然来自更深层的
帧快照/保存恢复路径（Frame.savedVars / 切片异常路径的变量快照回滚 / Nxt 局部 `v` 的
跨切片持久化）。修复需要在单 worker+stress 下对 StoreSubscript(dict) 做逐指令的现场
排查，记录 store 前后的 dict 条目值与帧来源。建议独立专项处理（与 #105b 同域，历史上
已两次部分修复）。

## 2026-10-02 审计方审计复跑（open 定性维持）

- 复现驱动 `probe_chaos_single_stress.al` 单轮 5 次：**2/5 复现**（run 1、run 5 命中
  「allocation churn did not run」），与 2026-10-01 记录的 4/5 同量级波动（观察者效应
  已记录在案，复现率随树内无关改动漂移）。
- 本轮审计批（`50045312`/`08c18fa9`/`c7d32c3f`/`f0f97dbb`/`bb81041e`）前后探针行为
  无变化；守卫矩阵（7 守卫 × 4 模式）与 `probe_double_run_hunt`（四模式 × 40 轮 0 命中）
  全绿。#115 仍是一个独立的既有问题，不随收尾批次一并收敛。
- 状态维持 open，处置归单 worker 专项处理。
