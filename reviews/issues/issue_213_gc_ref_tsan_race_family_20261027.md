# 213 — [gc/TSan] M:N 下 GC 引用操作与 slab 死引用金丝雀的数据竞争家族（DeadRefCanaryHitFast / GcHeader 旗标 / BufferCandidate）

- **类别**：GC/引用记账（slab 取证层 × 并发 mutator）
- **风险**：**高**（死引用探针无同步读已释放槽位，与槽位再分配写者构成真实 UAF 形竞争；GcHeader 非原子旗标跨线程读写；M:N chaos 下确定性触发）
- **日期**：2026-10-27
- **状态**：open（蓝军 #208 验收轮 TSan 判据发现；与 #207 单 open 面 premature-free/SLABTRAP 记账缺口同域）

## 观测行为（实测，Linux x86_64 9800X3D，TSan 构建 HEAD 9a275a52 + gc_children 修复）

`TSAN_OPTIONS=halt_on_error=0` 下三测试 ×3 轮全部报 race（零崩溃，rc=66 因
TSan 报告退出码）：

| 测试 | 每轮 race 报告数 |
|---|---|
| test_co_mn_chaos.al | 10-15 |
| test_co_park_registry_dedup.al | 9 |
| test_co_wait_chain_native_stack.al | 3 |

**报告分型（9 份日志全量帧面聚类，无例外）**：

| 帧面簇 | 说明 |
|---|---|
| `SlabAllocator::DeadRefCanaryHitFast`（gc.h:697）← `GcRefDeadProbe` ← `GcRef` | **探针线程读已释放槽位的金丝雀字**，另一线程同窗 FreeObject/再分配写同一槽位——读方零同步、无所有权威约 |
| `GcHeader` 旗标字段（sweepGrace/kCandidateFlag 邻域） | 部分旗标原子、邻近字段（marked 等）裸读写跨线程 |
| `GcUnrefImpl`/`GcCollector::BufferCandidate`（gc.cc:267） | 候选缓冲 push 与轮次消费的锁域不交叠面 |

**#208 面（coroNativeContext/CoroUnblock/parkedCorosMutex/earlyWake）零帧出现**
——#208 修复本体经 9 轮 TSan 判据成立（详见台账 #208 行）。

## 与既有单据的关系

- `tofix_issue_207`（EndSweep 排水 UAP）open 面自述：premature-free 记账缺口
  （SLABTRAP "not fully accounted" 341-570/682 每页）+ collect 持有挂死。本单
  的 DeadRefCanaryHitFast 竞争即该面在 TSan 视角下的同族呈现：**金丝雀探针
  与槽位生命周期管理（free→quarantine→refill）之间没有一致的所有权协议**。
- 探针为只读不直接崩（slab 页永不 unmap 的设计前提），但竞争读到的"死对象"
  判定本身不可信——既可漏报也可把存活槽位误判为死（误判 → 取证层伪造
  SLABDEAD bust），并腐蚀依赖该判定的引用扣减决策。

## 根因方向

1. **探针与槽位生命周期无协议**：`DeadRefCanaryHitFast` 直读槽位 `[8..16)`
   金丝雀字，不取 slab 页锁/代际戳。修复方向：读前快照代际/页代（shadow
   元数据先行，与 `MarkVerifyLooksFreed` 同法——该函数已经是"shadow 探针
   先行、不解引用"的正确范例），或金丝雀探针整体改 shadow 位图。
2. `GcHeader` 邻近旗标字段的原子性梳理（sweepGrace 已原子，核对 marked/
   claimed/kCandidateFlag 的访问线程约定，补原子或锁域文档）。
3. `BufferCandidate` 锁域审计（push 无锁？与 EndSweep 消费的 happens-before）。

## 复现

```bash
# <checkout>（Linux）TSan 构建：
PYTHON_BIN=python3 bash build.sh -T   # _py 目标可失败，lang/al 先行产出
cp build/lang/al output/bin/al && cp modules/*/lib*.so output/lib/ && cp build/lib/libhv.so output/lib/
export TSAN_OPTIONS=halt_on_error=0
for t in test_co_mn_chaos.al test_co_park_registry_dedup.al test_co_wait_chain_native_stack.al; do
  output/bin/al tests/coroutine/$t 2>&1 | grep -c "WARNING: ThreadSanitizer"
done
# 期望 0；实测 10-15 / 9 / 3
```

## 边界

- 是否红方 19 笔引入未定（7251a292 动过金丝雀探针面、efe96034 动过 FreeObject/
  pending 路径；DeadRefCanaryHitFast 本体更早存在）。TSan 基线对照（090146ee
  同构建）待补——蓝军本轮机器预算未覆盖，交红方修复会话前置确认。
