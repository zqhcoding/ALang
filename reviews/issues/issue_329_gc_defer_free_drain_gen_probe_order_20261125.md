# Issue #329: [gc/ASan·中] deferred-destroy 代际腰带在 ASan 构建先读毒化区、后跑探针：本应退休却仍驻留的条目反而触发 use-after-poison

- **分类**: GC / `146a16de9`（#221 方向 1 腰带）引入的判序缺陷
- **风险**: **中**。腰带声称是"MemDebug 无关"的 O(1) 后备，实际顺序恰好相反：
  MemDebug/ASan 开启时，「已释放未复用」的驻留条目（腰带的设计保护对象）会在
  影子安全探针之前被 `CandidateGenOf` 直接 memcpy 读取 offset 10..11（落在
  free 时毒化的 `[8..size)` 窗）→ use-after-poison 硬故障。发布版无此问题
  （读位合法），所以 #221 的 8/8×双平台采样不构成对该判序缺陷的反证。
- **日期**: 2026-11-25（审计方审计 146a16de9 逐 diff）
- **状态**: resolved（2026-12-07 审计方验收通过，见 `reviews/issues/tofix_issue_329_resolved.md`）。原状态记录：**tofix（2026-11-27，待审计方验收）**

## 复现测试用例

无入库守卫：触发需要在 defer 与 drain 之间、该槽被其他路径释放且未复用的竞争窗口
构造（#221 本体形态），没有确定性的独立复现路径。复现判据以代码证据为主，并以
未来 `[DRAINDBG] stale>0 且 ASan 构建 rc=0` 的观测作为验收辅助。

## 源码证据

- `lang/c/vm/gc_destroy.cc:117` `if (CandidateGenOf(h) != entry.gen)` 位于
  `:126` 的 `memdbg::MemDebugOn() && slab().AsanProbeRangePublic(h+8, 8)` 之前。
- `lang/c/vm/gc_types.h:235-239` `CandidateGenOf` = 明文 memcpy offset 10..11。
- `lang/c/vm/gc_slab.h:275-279` free 即毒化 `[8..size)`（含 10..11）。
- 同仓纪律先例：`lang/c/vm/gc_newborn.cc:111-131`，「Freed-slot guard
  BEFORE the identity read」，注释明记该倒序曾产 prune use-after-poison 崩溃
  （fibonacci smoke），cycle 游走亦经 `SafeReadQword`（`gc_cycle.cc:530-533`）。
- `gc_destroy.cc:112-116` 腰带注释自称"unlike the ASan shadow probe below
  this check works with MemDebug off"。论据在非 ASan 构建下成立，但判序错位
  使 ASan 构建失去既有保护层。

## 修复方向建议

一行调序：探针先于代际读（或 `CandidateGenOf` 改用 `SafeReadQword`+影子
预判），参照 `PruneNewborns` 的写法即可。附带建议：为 `[DRAINDBG]` 的
`stale=` 桶补一条可持久记录的观测路径（当前仅 AL_GC_STATS=sweep 打印、
没有测试断言覆盖），使腰带是否真的在拦截可以被判定。

**验收标准**：调序后 ASan 构建 FULL 模式 stress 采样零 use-after-poison。
腰带语义不回退（非 ASan 构建 stale 跳过率不变）。
