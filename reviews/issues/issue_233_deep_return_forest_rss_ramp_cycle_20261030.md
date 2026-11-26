# Issue #233 — [gc/mem_suite] deep_return_forest 深返回森林 RSS 持续爬升不收敛（cycle 收集器默认形态）

- **分类**: 运行时（GC 的 cycle 收集器；深返回帧森林的 churn 负载，即对象被反复创建并丢弃）。缺陷
- **风险**: **中**（mem_suite 1/29 FAIL_LEAK，全量门禁红；RSS 以 ~150-220kB/sample 线性爬升，
  全程不收敛，约 300MB 未释放；不是崩溃问题，但生产长跑存在慢性 RSS 上升风险）
- **日期**: 2026-10-30
- **状态**: resolved（2026-11-01，`2a414461`）。根因：candidate-pin floor 的 claim 先清标志位、
  再做 CAS，并发递减在窗口内重复入队（同一对象两条条目、两个 pin），快照按条目扣减后 rc 失配，
  整个环结构（island）被丢弃，剩余的 pin 留在存活对象的 rc 上不释放。修复：claim 只以 CAS 定夺
  （CAS 赢才清标志位）；BufferCandidate 的 pin 改为与 claim CAS 在同一个 rc 字上仲裁的 fetch_add
  （pre=0 即 claim 赢，不入队、不复活）。deep_return_forest 由 FAIL_LEAK（240s 斜率）转为 PASS
  （约 2s 跑完，递减到 floor 重量，RC 内联回收）；island/dropMismatch 归零；attr-cycle 绿。
- **残留（另立跟踪）**：promotion_churn 的 Node 环形态 live 仍在爬升。并行形态下重复条目仍偶发
  （DUPDBG 探针实证：第二次入队时标志位已置位、rc=4，说明存在"标志位被清而首条目未消费"的窗口；
  嫌疑集中在 claim 的 DeferFree 路径与 EndSweep absorb 的交互），island 因此整轮丢弃。回收路径
  此前被保守丢弃掩盖的 root-census 缺口，也在 island 真正回收时暴露出来（最小化复现曾出现
  AttributeError 过早释放现象，回退 entryCount 交叉校验后消失）。两条均在 issue_239 关联调查中记录。
- **另证（2026-11-01）**：test_co_safepoint_straggler_watchdog 在会话起点基线（0fc01199）即稳定
  失败（CHILD-DONE，watchdog 未触发），早于本批全部改动，属于既有的计时问题。
- **关联**: #230（同日 FULL 模式 sweep 的 grace 对象未回收，已修复）、`67cc4b4d`（cycle round drain）、`f05b3fec`（trapped 页释放）、10-24 的条目（native-iterator churn 的一族泄漏）

## 观测行为（实测，macOS arm64，Release，monitor RSS 斜率判定）

```
用例: tests/gc/mem_suite/src/mem_gc_deep_return_forest.al（AL_GC_THRESHOLD=5000，2ms 采样，240s 预算）
HEAD（优化批次后）:  FAIL_LEAK  221.96 -> 163.5 kB/sample（~307MB 未释放）
同树批次前二进制:    FAIL_LEAK  188.42 -> 144.8 kB/sample（~294MB 未释放）
全量套件（同日）:     mem_suite 28/29，唯一失败即本用例；其余 28 用例全 PASS
```

特征：RSS 锯齿波峰值整体单调抬升，采样斜率全程为正、不收敛。用例形态为深返回
帧森林的 churn：大量嵌套调用的帧对象反复构建再丢弃，AL_GC_THRESHOLD=5000
低阈值高频触发 barrier 轮次。

## 与性能优化批次的无关性（同日 A/B 对照已排除）

同窗口用批次前的二进制（当前 HEAD 减去当日 4 个 perf 提交）复跑同一用例做 A/B 对照：
FAIL_LEAK 特征一致（斜率与未释放量同量级）。泄漏由 10-26 之后、本批次
之前的 master 提交引入。嫌疑提交：`67cc4b4d`（cycle round 补 drain）、
`f05b3fec`（trapped 页释放）、`449a71ef`（quarantine 溢出回收）、
`b28d3d7d`（direct-root census 裁定锚定）、10-30 的 #230 一族修复
（grace 位域收窄与 keep 印记改位）。10-26 的记录（"mem_suite 29/29"）
是该用例最后已知的 PASS 点。

## 根因方向

1. 深返回帧的 HeapFrame 与帧栈释放路径在 cycle 模式下未回收：帧对象经过
   DeferDataChildRelease/DeferFree 的延迟释放链，如果 drain 漏掉某一
   帧形态（如嵌套 wait-drive assist 帧），其 pin 单位悬置，rc 被固定，
   每轮 live 随之爬升；
2. candidate-pin floor 的存活判定与帧 forest 的共享子结构（frame vars
   指向同一容器）交互：floor CAS 失败路径反复重入候选缓冲，每轮重复
   计数但从不裁定；
3. newborn 注册表对"出生即被帧持有的帧对象"的 prune 裁定与
   kNewbornPruneThreshold 低阈值（用例强制 5000）交互放大。

## 当日诊断（决定性证据链，AL_GC_STATS=1 + 临时探针，探针已移除、计数器已入库 `7ca929f`）

每轮 `[GCROUND]`：`island=74000-88000 dropClaimed=0 dropMismatch=49000-56000
freedTotal=0`。island 每轮被识别，但因 rc 快照失配被整体丢弃（与
destroy-claim 无关），且任何 victim 类都不入账。

失配成员的形态（`[GCISLAND]` 一次性面包屑）：同一地址有 2-4 条有效
snapshot 条目（`entries=2..4`），全部 `gen=0`（槽位从未释放，即同一批
存活对象被反复列为候选）。per-entry pin 扣减把 visited rc 打成负值
（`visitRc=-1/-2`），而 check 时 actual rc=2。窗口内
`candidatePending_` 约 17-20 万条，其中约 14 万条是同一地址重复入队
（flag 去重在窗口内被绕过，约 1.7 次/对象；标志位在存活对象上被清除的
路径未定位，全部 `fetch_and` 位点均为正确掩码）。

修复尝试与回退（同日）：按"entryCount=条目数"修正交叉校验预期，并让
tail 按条目无条件释放后，island 真正被回收（`freedTotal=2292
rc>0=2292`、`dropMismatch=0`、候选积压从 ~18 万降到 5359），但随即出现
SIGBUS 崩溃（`GcRef` 经 `IntrConv` 打在已释放槽位，free-site 毒化
特征值）：重复条目的 pin 并非都是真实单位（疑似新生儿标志位交易的净零
单位），按真实单位回收会过早释放活对象。已回退到保守丢弃（现状是泄漏保留但无崩溃），
证据与修复方向记录于此。

## 修复方向（下一步）

1. 让重复候选变得可靠：要么在 BufferCandidate 入队侧强制单 candidacy
   （定位标志位被清的路径），要么先证明每条目的 pin 单位是真实增量
   （排除新生儿标志位交易的净零单位），之后再按 entryCount 回收；
2. 回收路径可靠后，island 才能对多条目成员安全释放；
3. 验证范围：本用例 PASS、mem_suite 29/29、全量套件绿、gc 压力轮。

## 复现命令

```
cd <checkout>
AL_GC_THRESHOLD=5000 output/bin/al tests/gc/mem_suite/mem_monitor.al \
  --label deep_return_forest --interval 0.002 --budget 240 \
  --output /tmp/drf.json -- \
  output/bin/al tests/gc/mem_suite/src/mem_gc_deep_return_forest.al
# 期望 PASS；当前 FAIL_LEAK（RSS 斜率不收敛）
```

## 附注

- 邻接调查会话（另一 checkout）当日已在深入排查本用例（长时间高 RSS 运行），
  本工单提供批次前后的 A/B 归因，避免与性能批次混淆。
- 修复后验证：本用例 PASS、mem_suite 29/29、全量套件绿。
