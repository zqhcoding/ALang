# Issue #253 — [gc/设计] 注册批量 splice 两次失败定案：FreeObject 级联递归死锁 + all-objects 链表身份腐坏（gen 16 位不足）

- **分类**: 运行时（GC × 对象出生路径 × all-objects 注册批处理设计）
- **风险**: **低**（设计记录 + 两次尝试均已回退，主线上无行为变化；为后续出生路径优化提供已验证的失败模式与前置条件）
- **日期**: 2026-11-02
- **状态**: **open（设计项；两次实现尝试均已回退）**

## 背景

RegisterObject 每分配付 registerMutex_ 锁 + 侵入式链表头插（~20-30ns）——class_instantiate
等出生密集行的残余成本之一。本会话两次尝试批量化，均以发布构建崩溃/楔死告终，全部
回退（`86718afc` 落地后 `2019ca5a` 回退）。

## 失败模式一（第一次尝试）：FreeObject 级联递归死锁

设计：注册改 TLS 批量（kPendingRegFlag 置位 + gen 条目），销毁前 splice 的
parked/unlink 决策移入 registerMutex_（与 splice 互斥）。错误：把 regLock 的作用域
提升到整个 FreeObject——**析构级联（finalizer → 子 unref → 递归 FreeObject）在持锁
状态下递归进入 FreeObject，每层再取同一非递归互斥 → 自死锁**。既有代码注释明确
标注"each takes the mutex for its own unlink, so no recursion on this mutex occurs
here"——作用域纪律是承重墙。表现为 select-timeout 形态的 quiescent-pump 楔死
（watchdog 30s abort）。收窄作用域至 unlink 决策块后死锁消除。

## 失败模式二（第二次尝试，含模式一修复）：all-objects 链表身份腐坏

FreeObject 作用域修复后，mem_suite string_join（字符串构建 churn）SIGSEGV：
`~VM → CleanupCoroNativeContexts` 遍历 all-objects 链表时，节点 next 指针为
GcString 载荷内容（fault addr = ASCII 文本）——**一个已被释放并复用为 GcString 的
槽位被批量 splice 链入链表**，链表遍历把字符串载荷读作 prev/next。

根因：条目身份校验依赖 16 位 slot generation（CandidateGenOf，bytes 10..11），而
身份只在**push 时**采样、**splice 时**比对——两次采样之间该槽位被释放/复用的次数
无上界（字符串构建 churn 的同桶槽位高速轮转），16 位回绕后 gen 比对失效。既有
candidate 处理与 newborn prune 用同一 16 位 gen 但存活窗口 ≤ 一个轮次/注册表窗口，
同槽 65536 次释放的概率模型不成立；注册批量的窗口由"到达点冲刷 + 256 上限"决定，
在 string churn 下同槽释放次数显著上升，窗口假设被打破。

**附带确认**：`SafeReadQword` 探针门控（ASan/trap 下必须探针、release 普通读）与
FreeObject 的 mutex 内旗标重取均正确工作（模式一修复后无死锁复发）——失败集中在
身份窗口这一独立维度。

## 修复前置条件（下一次实现的约束）

1. **身份窗口必须有界且可证**：要么条目携带 64 位 slot serial（头部无空位——需
   布局变更），要么冲刷窗口内同槽释放次数有上界证明（当前无此证明）；
2. FreeObject 的 mutex 内旗标重取 + 锁作用域纪律（模式一修复）保留；
3. 候选/新生体系的 16 位 gen 同样存在理论回绕面——窗口假设（"同槽 65536 次释放
   不可能"）应在台账记录为显式假设，任何拉长条目存活窗口的改动都要重新审视。

## 复现命令

```
# 尝试性补丁已回退；两次失败形态：
# 1) regLock 作用域覆盖级联 → select-timeout 形态 quiescent 楔死
# 2) 作用域修复后 → string_join SIGSEGV（链表节点读出字符串载荷）
# 单据记录结论，无树内复现。
```
