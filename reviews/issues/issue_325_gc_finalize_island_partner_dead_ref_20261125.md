# Issue #325: [gc/full 模式·高] method-form `__finalize` 延迟队列持有同轮已释放的伙伴对象，出现死对象引用即必崩

- **分类**: GC / `#293` 修复（fda88fc95）的 full 模式提取路径
- **风险**: **高**，确定性崩溃（release 与 ASan+AL_MEM_DEBUG 均命中，5/5、3/3）：
  带 `__finalize` 的对象与它引用的伙伴同轮回收时，drain 执行方法体读到已释放
  对象（`[SLABDEAD] ref on freed object` → RuntimeError "object already freed"，
  rc=1）。修复前的形态（回调不触发）只是丢失能力；修复后同一形态**变为必崩**，
  属于修复引入的新危害。
- **日期**: 2026-11-25（审计方对 #293 修复批次审计）
- **状态**: resolved（2026-12-07 审计方验收通过，见 `reviews/issues/tofix_issue_325_resolved.md`）。原状态记录：**tofix（2026-11-27，待审计方验收）**

## 现象（实测）

复现：`w=Watched(); x=Node(); w.n=x; x.back=w; arr=[w,x]` 后整图失联，
再执行 `gc.collect("full")` 和后续安全点：drain 运行 `w.__finalize` 内 `self.n.val`
时引用了死对象而崩溃。release 输出摘录：

```
[CRASH] why: dead-object ref (refcount path reached freed slab memory)
[SLABDEAD] ref on freed object: obj=0x104f3fc10 loadedCount=0x...0000
[AL3001] RuntimeError: object already freed: ref on a dead object
```

## 复现测试用例

- `tests/gc/test_gc_finalize_partner_island.al` —— 守卫用例，固定「churn 6 轮全部完成、
  不触碰已释放内存」的契约，churn 指反复创建并丢弃对象。当前**预期失败（红）**：
  rc=1，死对象引用崩溃。

## 源码证据与根因方向

- `lang/c/vm/gc_full.cc:592-612`：method-finalize 成员在 **pin pass 之前**从
  `toFree` 提取（消除其参与 sweep pin 的资格），注释的前提是「queue 的 unit 与各槽位
  单位使属性可达子图保持在 rc 0 之上，所以后续路径不会把伙伴判死」。这个前提对
  **rc-positive 的同轮成员不成立**：伙伴经 `CollectDataChildrenNow` 或 rc>0 判定同样
  进 `toFree`，并在本轮 `FreeObject`（`gc_full.cc:666-680`），而提取成员的属性槽
  原封不动地还指向它。
- 对照 EndSweep 路径（`gc_destroy.cc:833-846` `DeferSweepFinalize`）：它在入队前
  **先清死伙伴槽**（`t_endSweepDeadSet` 降级为 clear），full-mode 提取路径没有
  等价处理。两条入队路径的纪律不一致。
- drain 完成级联 `GcUnrefNoCandidate(h)`（`gc_destroy.cc:862-868`）会对伙伴死槽
  再次 GcUnref。freelist 链接字位于 offset 0..8 的不毒化区，release 构建下会静默
  腐化 freelist；ASan 构建则在方法体读取属性时更早崩溃，本单实测即此形态。
- 附带发现（同一领域，审计方代码审读所得，未实测）：
  1. `gc_full.cc:681-685` 先 `refcount.store(0)` 再 `EnqueueFinalizeEntry→GcRef`。
     GcRef 的死引用探针（`gc_unref.h:50-55`，检测到含 kDestroyDeferredFlag 的
     标志组合即崩溃）在标志残留的场景可能**假阳性**炸出；提取先于 pin pass，
     使「归一 absorbed sweep pin」这条注释与实际时序不符。
  2. `pendingFinalizes_` 存裸 `GcHeader*`，没有 generation 配对
     （`gc_collector.h:1371`）。同日 `146a16de9` 给 `deferredFrees_` 补的防 ABA
     generation 配对没有镜像到这个队列；release 下 canary 探针是惰性的，回收槽的
     新占位对象若自带 finalize 标志，可能造成**提前派发与二次派发**。

## 修复方向建议

full-mode 提取路径应复用 `DeferSweepFinalize` 的死集纪律：把提取时机移到 pin pass
之后，并建立与 EndSweep 相同的死伙伴槽清理；或者提取后本轮立即清空成员
属性槽（降级为 clear）。两条入队路径还应统一 generation 配对以防 ABA。

**验收标准**：红守卫转绿，gc 聚焦套件全部通过。`tofix_issue_293` 确立的契约
（回调恰好触发一次）在含伙伴对象的形态下同时保持。

## 跨平台注记（2026-11-25 审计方）

本机 release 5/5、ASan 3/3 必定失败；GC full 模式逻辑与后端架构无关。Linux x86_64
因宿主构建环境缺 libssl-dev 当日无法复跑，顺延补验，这不影响定级。
