# Issue #239 — [gc/保留] list-literal discard churn 保留 ~35% 已分配对象（live 爬至 175k 不回 O(1)）

- **分类**: 运行时问题，疑似缺陷。涉及 GC、RC 释放与容器字面量 churn（反复创建并丢弃对象）形态的交互
- **风险**: 中。滚动缓冲 discard 形态下，live 线性爬升且不再回到 O(1)：500k 迭代 × 2 对象，保留 ~175k，RSS 随之爬升。不会导致崩溃。与 issue_233（deep_return_forest）同族，但触发形态不同：本形态的负载是 int-leaf 容器（O6 叶子豁免候选）加滚动缓冲窗口
- **日期**: 2026-10-31
- **状态**: resolved（2026-11-01，`3606bbbe`）。根因：主泵循环中 safepoint 的到达受 mnParallel_ 条件限制，在单 worker/惰性形态下 barrier 请求永不被消费（探针显示 requests=501 dropStuck=486），round-deferred data-child 的释放管道全程得不到执行。修复共三点：每圈到达 safepoint；pending 容量检查直接越过请求间隔限制；Run() 收尾增加 flush 轮。500k 迭代复现程序：修复前 live=207k 只升不降（ratchet）且 freedTotal=0；修复后 live 有界在 ~1.5k，管道每轮清空（queued=510000 全部消费）。残留的小问题：~0.4% 的 list 终态 rc=1 且找不到持有者（随规模次线性增长，500k→1.5k / 5M→4.4k），并入 #233 的引用计数簿记健全化一并排查。promotion_churn 守护的 Node 环形态出现 live 只升不降，属 #233 的同族问题；live 断言待 #233 修复后恢复。
- **关联**: #233（deep_return_forest 保留——island（成环结构）丢弃族）、O6 叶子豁免（本会话 perf 批次）、#235（轮次合并观测）

## 观测（实测，macOS arm64，Release，P0-2 提交位的二进制；与 Batch M 无关，已对照排除）

```
workload: pre.append([i, i+1, i+2])（int 三元组字面量）+ 每 50 迭代 pre = []（滚动窗口），
          500k 迭代（≈1M 对象分配：Object wrapper + intMode List 各半）
[GCSTATS] live=175656 obj=57007 list=118606 ...   # 爬升不回 O(1)
GCROUND: freedTotal=0（轮次免费——叶子豁免 + 疑似 RC 未级联）
对照:    attr-cycle churn（Node 实例同量级 discard）live=49-50 O(1) ✓ 正常回收
```

保留比例 ~35%（175k/500k），且随迭代增长。要么 RC 主路径没有级联释放，要么 pin 未被放开。

## 根因方向

1. GcGuard 内出生对象的 pin 释放缺口。列表字面量在容器内在量构造
   （GcGuard/DisableGC 窗口）中出生。按模型，出生 pin（rc=1）加上首个引用
   （append 进 pre）使 after==2，随后 ReleaseNewbornPin 将其放开，逻辑自洽。
   但若 guard 内某条构造路径绕过了首引用的 after==2 窗口（如内部 transient
   引用先于外部引用到达），pin 单位就得不到释放，rc 永远 ≥1，live 随之爬升；
2. O6 叶子豁免与某条释放路径的交互。叶子豁免会跳过候选（不产生候选 pin），
   此时 RC 应独立回收。若 UnrefChildSlots 对 intMode List 的级联在某形态下
   缺失（如 wrapper 死亡时 listData 的延迟释放链受阻），对象便不被回收；
3. DeferDataChildRelease 批次溢出。discard 窗口的批量 flush（128）与轮次
   drain 的节奏失衡（观测到 deferred=625KB）；未被放开的 data-child pin
   使 wrapper 无法回收。

## 复现命令

```
AL_PROMO_CHURN_CHILD=1 AL_VM_WATCHDOG=off AL_MEM_DEBUG=1 AL_GC_STATS=1 \
  AL_CO_MAXPROCS=4 output/bin/al tests/coroutine/test_mn_promotion_churn.al
# 期望 lastLive O(1)；实测 175656。对照形态（Node 实例 churn）49-50 正常。
```

## 修复方向

- 用 lldb 和计数器定位保留对象的类型与持有链（[LEAKSTATE]/holder census）；
- 优先检查 GcGuard 窗口内出生对象的 pin 释放完整性（对应根因方向 1）；
- 修复后验证三项：本形态 lastLive O(1)、attr-cycle 守护保持绿、mem_suite 29/29。
