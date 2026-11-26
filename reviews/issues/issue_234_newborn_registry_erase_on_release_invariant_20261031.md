# Issue #234 — [gc/设计] newborn 注册表"释放即擦除"不变量是结构承重约束：无锁释放必须配 TLS 批量所有权（含一次失败的实现尝试记录）

- **分类**: 运行时（GC × cycle 收集器 × newborn 注册表设计）
- **风险**: 低（本单是设计记录，回退干净，主线上无行为变化。为后续移除互斥锁的工作提供已验证的约束与方向）
- **日期**: 2026-10-31
- **状态**: resolved（2026-11-01，`e33a5922`）：TLS 批量方案已按设计约束实现。出生 = TLS push（无锁）+ 阈值触发；首引用释放 = kBirthPinFlag 仲裁（无注册表、无锁）；到达点冲刷（每圈一次锁，摊销）+ prune 逐条普通读 stamp/gen 分类（无 SafeReadQword）；worker/池线程退出由 TLS 析构冲刷；teardown 清 pending + epoch。A/B（2×5 轮）：list_append_pop 1.50→1.39s、gc_throughput 0.35→0.34、class_instantiate 0.72→0.71、slice_copy 平；coroutine/gc/exception/error 焦点 304/307（既有计时波动范围内）。

## 背景

newborn 注册表当前每次分配付 2 次 `newbornMutex_` + hash 操作（出生 emplace + 首引用 erase），
是分配 churn（反复创建并丢弃对象）相关基准行（slice_copy/list_append_pop/class_instantiate）的残余成本主体之一。
本次尝试消除首引用释放路径的互斥：释放改为 `kBirthPinFlag` 的 `fetch_and` 仲裁（首引用
与 prune 之间恰好只有一方胜出），条目不再随释放擦除，prune 改为逐条目身份校验
（`SafeReadQword` 探针：stamp + generation）后分类。

## 实测（macOS arm64，Release，同窗交错 A/B 各 5 次）

```
slice_copy:       797 -> 1384ms（+70%！！）
list_append_pop:  1807 -> 1819（~平）
class_instantiate 1057 -> 1050（~平）
gc_throughput:    384 -> 378（~平）
```

## 根因（定案）

"释放即擦除、注册表始终为空"这条不变量是结构承重约束。释放不擦除后，条目累积到下一次 drain 轮
（100ms 合并窗口），prune 对每条累积条目执行 `SafeReadQword`——macOS 上是
`vm_read_overwrite` mach trap（实测 ~470ns/条，见 attr-cycle 守护子进程单轮
prune=37ms/78k 条）。分配速率 × 100ms 窗口 ≈ 26 万条积压 → 每次 prune 100ms+
系统调用成本，完全抵消了移除互斥锁节省的 ~40ns/对象。

附带确认：slab 页进程退出前不解除映射，对已释放槽位头部的普通读取是内存安全的
（毒化值/generation 字就在原位）。因此身份校验不需要系统调用，普通读 + stamp/gen 比较即可。
这一修正让 TLS 批量方案的成本模型成立。

## 修复方向（下一次实现的设计约束）

1. **TLS 批量所有权**：出生 = `kBirthPinFlag`（已有）+ TLS vector push（无锁）；
   首引用释放 = 标志位仲裁（无锁，不碰任何注册表结构）；prune = 各线程在自己的
   safepoint 到达点冲刷自己的批量（gcPendingFlag_ 时），collector 侧分类。
   三个路径零互斥、零系统调用。
2. 冲刷校验用普通读 + stamp/gen（非 SafeReadQword）；epoch 检查保留（teardown 语义）。
3. 生命周期补点：worker 退出冲刷自身批量（MnWorkerLoop 尾）、PoolQuorumLeave 冲刷、
   teardown epoch 批量作废。
4. 触发：TLS 深度 > kNewbornPruneThreshold 请求 drain 轮（现有语义）。
5. 验证范围：gc/mem_suite/coroutine/exception 焦点 + churn 基准行交错 A/B +
   abandoned-newborn 语义守护（标志位保持置位的晚引用仲裁释放）。

## 复现命令（本次尝试的回归形态，供复核）

```
# 尝试性补丁已回退；此条记录结论。回归形态：释放不擦除 + prune 逐条
# SafeReadQword，slice_copy 同窗 +70%（797 -> 1384ms）。
```
