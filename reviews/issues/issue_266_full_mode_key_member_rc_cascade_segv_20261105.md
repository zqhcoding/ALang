# 266: [运行时 GC/高] FULL 模式 mark-sweep 在 key-member 环工作负载上确定性 SIGSEGV（RC 级联释放通道）

- **分类**: 运行时（GC × FULL mark-sweep × RC 级联销毁通道）内的缺陷
- **风险**: 高（限于诊断模式）：`AL_GC_MODE=full` 下该工作负载 5/5 确定性崩溃，不是 flaky（偶发失败）。生产 rc/cycle 路径不受影响（cycle 门 28+1 全绿；P1 模式翻转前 mem_suite 默认即 cycle 门，从未把 full 模式放进门禁，故该缺陷此前不可见）
- **日期**: 2026-11-05
- **状态**: resolved（2026-11-06 根因定位并修复；mem_suite 门已迁回 full 模式 29/29）

## 观测行为（实测）

`AL_GC_MODE=full AL_GC_THRESHOLD=5000 AL_CO_MAXPROCS=1 AL_CO_MN=1` 跑
`tests/gc/mem_suite/src/mem_gc_cycle_key_member.al`（dict 以对象为键、键回指 dict 的环形状，30 轮替换 churn（反复创建并丢弃对象））：

- 前 5 个诊断轮正常：`freedTotal` 0/0/4245/274214/294800，`graced` 峰值 **910422**（issue_230
  的 sweep-grace 积累形态），`rc>0` 受害者为主；
- 第 6 轮前后主线程 SIGSEGV（exit 139），崩溃栈（dladdr 符号化）：

```
frame[3] lang::vm::SlabAllocator::Free(void*, unsigned long)
frame[4] lang::vm::GcCollector::FreeObject(lang::vm::GcCollector::GcHeader*)
frame[5] lang::vm::GcUnrefImpl(lang::vm::GcCollector::GcHeader*, bool)
frame[6] (anonymous namespace)::ReleaseChildSlot(lang::vm::Slot&)
frame[7] lang::vm::GcCollector::UnrefChildSlots(lang::vm::GcCollector::GcHeader*)
frame[8] lang::vm::GcUnrefImpl(...)
frame[9] (anonymous namespace)::ReleaseChildSlot(lang::vm::Slot&)
```

即 RC 级联销毁（不是 sweep 清扫自身，也不是 EndSweep drain）在 FreeObject→slab Free
上触雷。与 #221（ASan use-after-poison @ EndSweep deferred-destroy drain）、
#230（full 模式 sweep-grace 积累）同族但站点不同：清扫释放的 `rc>0` 岛成员
（带 0x7FFFFFFF 岛钉）与其 RC 级联的交叠窗口。

## 复现命令

```bash
AL_GC_MODE=full AL_GC_THRESHOLD=5000 AL_CO_MAXPROCS=1 AL_CO_MN=1 \
  timeout 240 ./output/bin/al tests/gc/mem_suite/src/mem_gc_cycle_key_member.al
# 5/5 exit=139（release 构建；崩溃转储走 AL_CRASH_DUMP_DIR 通道）
```

同用例 `AL_GC_MODE=cycle`（mem_suite 门语义）5/5 PASS；不设 `AL_GC_THRESHOLD`
（自适应阈值）的 full 直跑未复现：大阈值下诊断轮次数少、级联窗口未命中。

## 影响

- mem_suite 泄漏判定无法迁往 full 门（28/29，key_member FAIL_CRASH）。泄漏门禁语义
  维持 cycle 收集器；
- full 诊断会话在此类 key-member 环 churn 上不可用：跑不完即崩，诊断价值失效；
- 生产 rc/cycle 路径零影响（崩溃全链在 RC 级联 × 岛钉释放的交叠，cycle 门无
  mark-sweep 的 0x7FFFFFFF 钉语义）。

## 根因方向

方向一（首要怀疑）：full 清扫对 `rc>0` 受害者的钉释放顺序。岛成员被 `0x7FFFFFFF`
固定后按"finalizer → UnrefChildSlots → free"序列走查，但清扫批次内非岛成员的
RC 级联（最后 pin 释放后的 `_Exit` 前普通 destroy）可能级联
进入已释放/已清扫的子图（graced 两轮宽限与 0x7FFFFFFF 钉的交叠）；对齐 #221
开发方实验的"stale-referenced-object"方向。

方向二：graced 峰值 91 万（issue_230）说明宽限队列在大 churn 下膨胀，两轮宽限
内对象状态跨轮演化（第二轮才判死的第一轮 graced 成员 vs 第一轮已释放的子图），
宽限重判路径对已释放子槽的判定缺护栏。

## 根因（2026-11-06 定案，ASan 现场排查）

ASan 构建 3/3 复现，报告 `use-after-poison` 出现在 `SweepBatchIslandVerdicts`
reverse-map 构建时对 `target->marked` 的读取上：存活对象的槽指向已释放对象。
[VERDICT-STALE] 探针（读毒前先做 safe-read 排查）点名两端：src = rc=0 的
Dict/Set 数据子（orphan-keep 形态存活），target = 带 0x7FFFFFFF 钉 + splice
自链 + free canary 的 verdict 判死者。

链路：verdict 判死一座岛时，`CollectDataChildrenNow` 只把 rc==0 的数据子纳入回收；
带借用钉（rc>0：iterator 持有、已排队的延迟释放票据）的数据子被跳过并跨轮
存活，其 entry 槽仍指向本轮已判死释放的岛成员。同轮 EndSweep drain（或后续
轮次钉耗尽时）`DrainPendingDataReleases → GcUnrefNoCandidate(数据子)` →
rc 归零走析构 → 对已释放成员 `GcUnref`。release 构建经 RC 级联放大为
`SlabAllocator::Free` SIGSEGV（本单崩溃栈），ASan 构建则表现为下一轮
verdict 走查的 use-after-poison。与工单初判的两个方向均不同：既非钉释放顺序、
亦非宽限重判护栏，而是判死岛的存活数据子与其 entry 槽之间的一致性缺口。

## 修复（2026-11-06 落树）

`lang/c/vm/gc_full.cc`：
1. `CollectDataChildrenNow` 对跳过的借用钉数据子记入 `survivingDataChildren`；
2. SweepPhase 在 0x7FFFFFFF 钉 pass 之后立即对其跑 `UnrefChildSlots`：指向
   判死成员的 entry 对钉 unref（被吸收，成员的释放归其自身 toFree 处理），
   指向存活对象的 entry 正常归还单位；数据子缓冲为借用窗保持存活，后续死亡
   走空槽。释放在钉 pass 之后（此前 unref 可能把 toFree 成员打到 rc==0、被
   rc 路径提前释放、与自身 toFree 处理双释放）。

`lang/c/vm/core/gc_roots.cc` + `vm.h`（纵深防御）：
3. verdict 批量判定新增 `Deferred` 裁决：闭包触达未过期宽限的未标记成员时整
   组延期（uncached，下轮重判），宽限 cohort 分裂的岛不再半判死；
4. reverse-map 构建在读 target 头部前做 slab 毒探针（`AsanProbeRange` 公有化），
   残余陈旧槽不再裸崩，而是带两端身份先报 [VERDICT-STALE]。

## 验证

- 复现命令 5/5 exit=0（release；修复前 5/5 exit=139）；ASan 构建 8/8 全绿；
- 自适应阈值（不设 AL_GC_THRESHOLD）与 cycle 模式直跑均 rc=0；
- `tests/run.sh --only gc` 54/54 × 5 轮；mem_suite 门迁回
  `AL_GC_MODE=full` 29/29（run.sh + run.ps1 同步，注释改写）；

修复归属：TIDE 运行时自有缺陷，本仓修复；修复后 mem_suite 门再评估迁回
`AL_GC_MODE=full`（泄漏判定对"根可达者存活、其余回收"的地面真值语义仍然成立）。
