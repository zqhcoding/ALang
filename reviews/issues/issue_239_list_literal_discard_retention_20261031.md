# Issue #239 — [gc/保留] list-literal discard churn 保留 ~35% 已分配对象（live 爬至 175k 不回 O(1)）

- **分类**: 运行时（GC × RC 释放 × 容器字面量 churn 形态）——疑似缺陷
- **风险**: **中**（滚动缓冲 discard 形态下 live 线性爬升不回 O(1)：500k 迭代 × 2 对象保留 ~175k；RSS 随之爬升。非崩溃面；与 issue_233（deep_return_forest）同族但触发形态不同——本形态是 int-leaf 容器（O6 叶子豁免候选）+ 滚动缓冲窗口）
- **日期**: 2026-10-31
- **状态**: **resolved（2026-11-01，`3606bbbe`）：主泵循环 safepoint 到达被 mnParallel_ 门控——单工/惰性形态下 barrier 请求永不消费（探针 requests=501 dropStuck=486），round-deferred data-child 释放管道全程饥饿。修复=每圈到达 + pending 容量旁路请求间隔 + Run() 收尾 flush 轮。500k 迭代 repro：live=207k 棘轮 freedTotal=0 → ~1.5k 有界、管道每轮清空（queued=510000 全消费）。残留小面：~0.4% list 终态 rc=1 无 holder（次线性，500k→1.5k / 5M→4.4k），归入 #233 记账健全化一并查。promotion_churn 守护的 Node 环形态棘轮 = #233 面，live 断言待 #233 修复后恢复。**
- **关联**: #233（deep_return_forest 保留——island 丢弃族）、O6 叶子豁免（本会话 perf 批次）、#235（轮次合并观测）

## 观测（实测，macOS arm64，Release，P0-2 提交位二进制——与 Batch M 无关，已对照排除）

```
workload: pre.append([i, i+1, i+2])（int 三元组字面量）+ 每 50 迭代 pre = []（滚动窗口），
          500k 迭代（≈1M 对象分配：Object wrapper + intMode List 各半）
[GCSTATS] live=175656 obj=57007 list=118606 ...   # 爬升不回 O(1)
GCROUND: freedTotal=0（轮次免费——叶子豁免 + 疑似 RC 未级联）
对照:    attr-cycle churn（Node 实例同量级 discard）live=49-50 O(1) ✓ 正常回收
```

保留比例 ~35%（175k/500k）且随迭代增长——RC 主路径未级联或 pin 滞留。

## 根因方向

1. **GcGuard 内出生对象的 pin 释放缺口**：列表字面量在容器内在量构造
   （GcGuard/DisableGC 窗口）中出生——出生 pin（rc=1）+ 首引用（append 进
   pre）→ after==2 → ReleaseNewbornPin 释放 ✓ 模型上自洽，但若 guard 内
   的某条构造路径绕过了首引用的 after==2 窗口（如内部 transient 引用先于
   外部引用到达），pin 单位滞留 → rc 永远 ≥1 → live 爬升；
2. **O6 叶子豁免与某条释放路径的交互**：叶子豁免跳过候选（无候选 pin），
   RC 应独立回收——若 UnrefChildSlots 对 intMode List 的级联在某形态下
   缺失（如 wrapper 死亡时 listData 的延迟释放链滞留），对象滞留；
3. **DeferDataChildRelease 批次溢出**：discard 窗口的批量 flush（128）与
   轮次 drain 的配速失衡（deferred=625KB 观测）——滞留的 data-child pin
   钉住 wrapper。

## 复现命令

```
AL_PROMO_CHURN_CHILD=1 AL_VM_WATCHDOG=off AL_MEM_DEBUG=1 AL_GC_STATS=1 \
  AL_CO_MAXPROCS=4 output/bin/al tests/coroutine/test_mn_promotion_churn.al
# 期望 lastLive O(1)；实测 175656。对照形态（Node 实例 churn）49-50 正常。
```

## 修复方向

- lldb/计数器定位保留对象的类型与持有链（[LEAKSTATE]/holder census）；
- 优先检查 GcGuard 窗口内出生对象的 pin 释放完整性（方向 1）；
- 修复后验证：本形态 lastLive O(1) + attr-cycle 守护保持绿 + mem_suite 29/29。
