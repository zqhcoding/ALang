# tofix_issue_259: fs.listDir × re.search 递归交错腐坏 slab（单线程确定性）

- **状态**: tofix（2026-11-04 修复落树，待审计方验收）
- **登记日期**: 2026-11-04
- **关联**: `issue_259_listdir_search_slab_corruption_20261104.md`；RED 守卫
  `tests/gc/test_gc_listdir_search_interleave_churn.al`

## 根因（定位证据链）

编译对象方法（`rg.search/match/fullMatch` + `findIter`）时，
`modules/re/re_adapter.cc` 有四处伪造了裸借用槽：

```cpp
LangSlot selfSlot;
selfSlot.type = LANG_SLOT_OBJECT;
selfSlot.value.objVal = regexObj;   // api->namespaceObj / ctx->regexObj，无任何 pin
```

该槽经 `BuildMatchObject`，由 `api->SetAttr(match, "re", srcRegex)` 存入。`129eb5c6`
（2026-10-21）给 `ApiSetAttr` 加上消费语义后，sink 侧 `ConsumeLangSlotGCRef`
按"Make* 交接 pin"的约定处理这个槽，但从未有人取过 pin：

1. 建 match 时：consume 对正则对象多释放了一次引用，属于幻影 unref；
2. match 死亡时：`UnrefChildSlots → ReleaseChildSlot` 释放已存储的 "re" 边，
   这一步本身是合法的。

净效果：每次编译对象 search 调用，正则对象的引用计数相对真实引用净漂移 −1。
以 rc=2 起步为例（`rg` 局部 1 + 自引用 "re" 边 1），两次调用后 rc 归零，对象经
纯 refcount 路径被提前释放。这与崩溃 dump 的 `gc rounds: none` 一致，无需任何
sweep 参与。释放后的 slab 槽被 listDir 的列表/字符串重分配覆写，`rg` 局部槽仍
指向已释放内存：后续 `HandleListMethod` 把带 `0xFFF2`（kTagString）NaN-box tag
的字符串 Slot 位型当作裸指针解引用（fault addr `0xfff200010258c780` 低 48 位恰在
slab 页内）。若幻影 unref 腐坏的是 freelist 链接，问题则最先暴露在
`SlabAllocator::Alloc/Free` 处。

隔离实验结果完全自洽：模块级 `re.search`（`voidRegex`，不设 "re" attr）不触发；
walk-only 与平铺 search 均不触发；只有编译对象与 listDir 重分配交错时才崩溃。

附带发现（随同一根因修复）：`ReRegexFindIterCtx.regexObj` 在原生迭代器 ctx 中以
裸指针持有正则对象，跨 `next()` 调用，违反 `MakeNativeIterator` 的"nativeCtx
不得持有 GC 引用"契约。临时正则（`re.compile(p).findIter(t)`）在被迭代之前就可能
被释放，属同族 UAF 隐患，此前被 RED 场景的必然崩溃掩盖。

## 修复

1. `lang/api/lang_module.h`：尾部追加 `SetAttrBorrow`（ABI 稳定追加模式）。存储
   语义与 `SetAttr` 完全一致（容器内槽位持有独立 GcRef），但不释放 `val` 携带的
   任何 pin，专供裸借用场景（`api->namespaceObj` 接收者等）。
2. `lang/c/vm/module_api.cc`：`ApiSetAttrBorrow` 实现（即 `ApiSetAttr` 去掉
   `ConsumeLangSlotGCRef`）+ `PopulateModuleApi` 接线。
3. `modules/re/re_adapter.cc`：
   - `BuildMatchObject` 的 "re" 回引改走 `SetAttrBorrow`（OBJECT 来源槽全部是
     伪造借用；模块级路径传 VOID 不设 attr，行为不变）；
   - `ReRegexFindIter` 创建时 `api->RetainObject(regexObj)`（迭代器生命周期
     pin），`ReRegexFindIterDestroy` 中 `api->ReleaseObject` 配对释放。
4. SPEC §20.4（双语）：sink 消费语义补注。SetAttr/ListAppend/DictPut/SetAdd
   为消费型（释放 Make*/参数 pin），裸借用必须走 `SetAttrBorrow`。

全树扫描确认伪造 OBJECT 槽位仅 re 模块四处（array/socket 的回引均走 Make*
交接 pin，合规）。

## 验证

- RED 守卫 `tests/gc/test_gc_listdir_search_interleave_churn.al`：修复前 rc=139
  （SIGSEGV，首次触及 HandleListMethod 时崩，3/3 确定性）；修复后 rc=0 PASS，
  120 matches ×5/5（本机 arm64 release）。
- ASan 构建 + `AL_MEM_DEBUG=1 AL_REF_REC=1`：rc=0，零 AddressSanitizer 报告；
- 聚焦回归 `--only gc,re`：4 轮 48/48 全部通过；
- `m.re` SPEC 契约（§14 Match 对象属性表）不受影响。模块级 Match 仍无 `.re`，
  编译对象 Match 的 `.re` 语义与对象身份保持原样。

## 残留观察

- 下游 freeloop 4 个 grep/tools 用例（外部 checkout）由报告方在修复同步后回归。
