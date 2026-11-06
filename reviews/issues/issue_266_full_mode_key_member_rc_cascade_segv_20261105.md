# 266 — [运行时 GC/高] FULL 模式 mark-sweep 在 key-member 环工作负载上确定性 SIGSEGV（RC 级联释放通道）

- **分类**: 运行时（GC × FULL mark-sweep × RC 级联销毁通道）——缺陷
- **风险**: **高（取证模式内）**：`AL_GC_MODE=full` 下该工作负载 5/5 确定性崩溃（非 flaky）。生产 rc/cycle 路径不受影响（cycle 门 28+1 全绿；P1 模式翻转前 mem_suite 默认即 cycle 门，从未把 full 模式放进门禁，故该缺陷此前不可见）
- **日期**: 2026-11-05
- **状态**: open（P1 模式翻转把 mem_suite 迁往 full 门时撞出；在迁移退回 cycle 门的同时立案）

## 观测行为（实测）

`AL_GC_MODE=full AL_GC_THRESHOLD=5000 AL_CO_MAXPROCS=1 AL_CO_MN=1` 跑
`tests/gc/mem_suite/src/mem_gc_cycle_key_member.al`（dict 以对象为键、键回指 dict 的环形状，30 轮替换 churn）：

- 前 5 个取证轮正常：`freedTotal` 0/0/4245/274214/294800，`graced` 峰值 **910422**（issue_230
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

即 **RC 级联销毁**（非 sweep 清扫自身、非 EndSweep drain）在 FreeObject→slab Free
上触雷——与 #221（ASan use-after-poison @ EndSweep deferred-destroy drain）、
#230（full 模式 sweep-grace 积累）同族但站点不同：清扫释放的 `rc>0` 岛成员
（带 0x7FFFFFFF 岛钉）与其 RC 级联的交叠窗口。

## 复现命令

```bash
AL_GC_MODE=full AL_GC_THRESHOLD=5000 AL_CO_MAXPROCS=1 AL_CO_MN=1 \
  timeout 240 ./output/bin/al tests/gc/mem_suite/src/mem_gc_cycle_key_member.al
# 5/5 exit=139（release 构建；崩溃转储走 AL_CRASH_DUMP_DIR 通道）
```

同用例 `AL_GC_MODE=cycle`（mem_suite 门语义）5/5 PASS；不设 `AL_GC_THRESHOLD`
（自适应阈值）的 full 直跑未复现——大阈值下取证轮次数少、级联窗口未命中。

## 影响

- mem_suite 泄漏判定无法迁往 full 门（28/29，key_member FAIL_CRASH）——泄漏门语义
  维持 cycle 收集器；
- full 取证会话在此类 key-member 环 churn 上不可用：跑不完即崩，取证价值失效；
- 生产 rc/cycle 路径零影响（崩溃全链在 RC 级联 × 岛钉释放的交叠，cycle 门无
  mark-sweep 的 0x7FFFFFFF 钉语义）。

## 根因方向

方向一（首要怀疑）：full 清扫对 `rc>0` 受害者的钉释放顺序——岛成员以
`0x7FFFFFFF` 钉住后按"finalizer → UnrefChildSlots → free"序列走查，但**清扫
批次内非岛成员的 RC 级联**（最后 pin 释放后的 `_Exit` 前普通 destroy）可能级联
进入已释放/已清扫的子图（graced 两轮宽限与 0x7FFFFFFF 钉的交叠）；对齐 #221
红方实验的"stale-referenced-object"方向。

方向二：graced 峰值 91 万（issue_230）说明宽限队列在大 churn 下膨胀，两轮宽限
内对象状态跨轮演化（第二轮才判死的第一轮 graced 成员 vs 第一轮已释放的子图），
宽限重判路径对已释放子槽的判定缺护栏。

修复归属：TIDE 运行时自有缺陷，本仓修复；修复后 mem_suite 门再评估迁回
`AL_GC_MODE=full`（泄漏判定对"根可达者存活、其余回收"的地面真值语义仍然成立）。
