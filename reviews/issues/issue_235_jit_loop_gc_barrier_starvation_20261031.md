# Issue #235 — [gc/观测] 容器字面量 churn（反复创建并丢弃对象）的收集轮次合并：GcGuard deferred 请求的 100ms 最小间隔是主导因素（JIT 饥饿假说已被数据否定）

- **分类**: 运行时（GC × GcGuard deferred 路径 × 轮次节奏）——本工单的性质是观测记录与文档化
- **风险**: **低**（轮次合并是有界的：deferred 请求被 `kGcRequestIntervalFloorMs=100ms`
  节流，窗口内积压量约相当于 ~100ms 的 churn 体量（实测 deferred≈625KB、候选 ≈ 数万条）。
  积压有界，仍在既有设计意图范围内。本工单记录正确机制，纠正本会话早先的错误假说）
- **日期**: 2026-10-31
- **状态**: **resolved（机制已定案，不存在缺陷，无行动项；本工单保留下来作为测量方法论的教训记录）**

## 观测（实测，macOS arm64，Release，AL_GC_STATS=1，文件捕获）

```
f-string 1M 分配:      JIT 开 5 轮 / 关 5 轮     （阈值 trip → 地板合并，~2 轮/秒）
list-discard 300k:     JIT 开 1 轮 / 关 1 轮     （容器字面量+append 全程 GcGuard 内）
char_at（26M 下标）:    JIT 开 0 轮 / 关 0 轮     （结果经既有 InternChar 缓存——零分配！）
attr-cycle churn:      1-2 轮（轮次随 JIT 编录时机在 0/1/2 间波动）
```

## 机制定案

1. **char_at 的 0 轮是零分配，不是 GC 问题**：`s[i]` 的结果走
   `VM::InternChar` → `VMExec::singleCharCache_[128]`（既有的一字符缓存，
   vm.h:436），热路径不执行任何 GcNew。没有分配就不会触发回收阈值。本会话早先
   把 char_at 当作"26M 次分配"的模型是错的（StoreUnique 路径从未执行，
   lldb 断点零命中证实了这一点）。
2. **容器字面量/append 在 GcGuard（DisableGC）内分配**：OnAlloc 走 deferred
   分支，请求被 `kGcRequestIntervalFloorMs=100ms` 节流，收集轮次因此合并到
   ~10/秒上限以内；窗口内的 deferred 释放/候选/新生注册积压量有界
   （约相当于 ~100ms 的 churn 体量）。
3. **JIT 饥饿假说被否定**：分配型负载在 JIT 开/关下轮次数一致（5/5、1/1）。
   trace 内无 safepoint 到达点这一理论缺口存在，但没有观测到带有实际分配量的
   实例。若未来出现这种实例，判据是"JIT 开关下轮次数出现分化"。

## 测量方法论教训（本次会话两次踩坑）

- **stderr/stdout 重定向顺序**：`cmd 2>&1 > /dev/null | grep` 在 bash 中
  stderr 先进入管道、stdout 再进入 /dev/null，这个形状是可用的。早先把它误判为
  坏管道，导致绕路。文件捕获（`> f 2>&1` 后 grep）则没有歧义。
- **先验证负载的分配事实，再推断轮次行为**：char_at 的 0 轮与"分配敏感"的
  直觉冲突时，应先用 lldb 或计数器确认分配是否真的存在。本例中 InternChar 早已
  缓存结果，因此 P0-1 优化是冗余的，已回退。
- **不编辑正在运行的 shell 脚本**：bash 对脚本是增量解析的，编辑会让它读到
  中间状态，本会话套件曾因 run.sh 语法错误而失败。
