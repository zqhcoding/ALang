# Issue #325 — [gc/full 模式·高] method-form `__finalize` 延迟队列持有同轮已释放伙伴——死对象引用必崩

- **分类**: GC / `#293` 修复（fda88fc95）的 full 模式提取路径
- **风险**: **高** —— 确定性崩溃（release 与 ASan+AL_MEM_DEBUG 均 5/5、3/3）：
  带 `__finalize` 的对象与它引用的伙伴同轮回收时，drain 执行方法体读到已释放
  对象（`[SLABDEAD] ref on freed object` → RuntimeError "object already freed"，
  rc=1）。修复前形态（回调不触发）只是丢失能力，修复后同形态**变为必崩**——
  属修复引入的新危害。
- **日期**: 2026-11-25（蓝军对 #293 修复批次审计）
- **状态**: **open**

## 现象（实测）

复现：`w=Watched(); x=Node(); w.n=x; x.back=w; arr=[w,x]` 后整图失联，
`gc.collect("full")` + 后续安全点：drain 运行 `w.__finalize` 内 `self.n.val`
→ 死对象 bust。release 输出摘录：

```
[CRASH] why: dead-object ref (refcount path reached freed slab memory)
[SLABDEAD] ref on freed object: obj=0x104f3fc10 loadedCount=0x...0000
[AL3001] RuntimeError: object already freed: ref on a dead object
```

## 复现测试用例

- `tests/gc/test_gc_finalize_partner_island.al` —— 守卫（钉「churn 6 轮全部完成、
  不触碰已释放内存」契约），当前**预期失败（红）**：rc=1，dead-object bust。

## 源码证据与根因方向

- `lang/c/vm/gc_full.cc:592-612`：method-finalize 成员在 **pin pass 之前**从
  `toFree` 提取（消除其 sweep pin 的参与资格），注释前提是「queue 的 unit + 各槽
  位单位使属性可达子图保持在 rc 0 之上，故后续路径不会判死伙伴」——该前提对
  **rc-positive 同轮成员不成立**：伙伴经 `CollectDataChildrenNow`/rc>0 判定同样
  进 `toFree` 并在本轮 `FreeObject`（`gc_full.cc:666-680`），提取成员属性槽
  原封不动指向它。
- 对照面：EndSweep 路径（`gc_destroy.cc:833-846` `DeferSweepFinalize`）在入队前
  **先清死伙伴槽**（`t_endSweepDeadSet` 降级为 clear），full-mode 提取路径没有
  等价处理——两条入队路径纪律分裂。
- drain 完成级联 `GcUnrefNoCandidate(h)`（`gc_destroy.cc:862-868`）会对伙伴死槽
  再次 GcUnref（freelist 链接字位于 offset 0..8 不毒化区，release 构建下静默
  腐化 freelist；ASan 构建在方法体读取属性时先行 bust，本单实测即此形态）。
- 附带（同域，蓝军代码审读，未实测）：
  1. `gc_full.cc:681-685` 先 `refcount.store(0)` 再 `EnqueueFinalizeEntry→GcRef`
     ——GcRef 死引用探针（`gc_unref.h:50-55`，旗标+kDestroyDeferredFlag 组合即
     bust）在旗标残留场景可**假阳性**炸出；提取先于 pin pass 使「归一 absorbed
     sweep pin」注释与实际时序不符。
  2. `pendingFinalizes_` 存裸 `GcHeader*` 无 generation 配对
     （`gc_collector.h:1371`）——同日 `146a16de9` 给 `deferredFrees_` 补的 ABA
     腰带未镜像到此队列；release 下 canary 探针惰性，回收槽新占位若自带
     finalize 旗标可致**提前派发+二次派发**。

## 修复方向建议

full-mode 提取路径复用 `DeferSweepFinalize` 的死集纪律（提取时机移至 pin pass
之后、建立与 EndSweep 相同的 dead-partner 槽清理），或提取后本轮即清空成员
属性槽（降级为 clear）；两条入队路径统一 generation 配对腰带。

**验收标准**：红守卫转绿；gc 聚焦套件全绿；`tofix_issue_293` 面（触发恰一次）
在含伙伴形态下同时保持。

## 跨平台注记（2026-11-25 蓝军）

本机 release 5/5 + ASan 3/3 必红；GC full 模式逻辑与后端架构无关，Linux x86_64
腿因宿主构建环境（缺 libssl-dev）当日不可复跑，顺延补验，不改变定级。
