# tofix_issue_141: slab 堆内陈旧写导致延迟的野指针解引用（FA 野写追猎）（red 方处置）

- **状态**: tofix（待审计方验收）
- **处置日期**: 2026-10-16
- **处置摘要**: 单据白盒审计定位的写者类（FindLoadedName 的模块 attrs 路径把
  FlatHashMap 内部指针交给开放 upvalue，attrs Rehash 后 InstStoreUpvalue 野写）
  已由 #164 修复（`84ae3685`：`fromFrameVars` 出参 + 非帧源捕获即快照 cell），
  本会话代码核验确认该路径不复存在。追猎期间 TSan 全量插桩另行暴露并修复了
  四类可达的跨 worker 野写候选（见 `tofix_issue_137.md`），其中容器快路径与
  等待槽两类，与单据记录的"陈旧写落点漂移"这一暴露形态同族。

## 写者审计闭环
- **SPEC 引用**: `A_LANG_SPECIFICATION.md` §21.6（所有权三条消化路径）、§22.5（GC mark-sweep）。#164 与 TSan 批次共同闭合了 slab 野写问题。

1. **#164 消除已定位写者（代码核验）**：`FindLoadedName`（call.cc:3569）带
   `fromFrameVars` 出参；非帧源（attrs 桶槽位/names 表项）统一改走
   `FindOrCreateCellUpvalue` 捕获即快照（isClosed cell，不进 openUpvalues_ 链），
   FlatHashMap 内部指针不再进入开放 upvalue。
2. **TSan 追猎（本会话）**：Apple clang 21 的 arm64 TSan 运行时可用（门禁配置过时，
   方案见 `docs/agents/tsan.md`）。全量插桩下 FA 应用冷缓存 boot 由 7 warnings +
   SIGSEGV 修复至 0 warnings + rc=0；mn_chaos 等 churn（反复创建并丢弃对象）守卫
   全部通过。修复的四类
   （懒缓存 rehash UAF / 等待槽原子化 / 容器快路径守卫 / 排查记录环原子化）覆盖了
   普通并发代码可达的野写路径。
3. **macOS TRAP 回归**：`test_gc_slab_trap_churn.al`（TRAP=1 + AL_GC_THRESHOLD=1）
   通过；FA pty soak（长时间浸泡运行）TRAP=1 15/15 全部通过、零金丝雀覆写
   （trap 判据健全，没有新的陈旧写暴露）。

## 保留项（交审计方复核）

- 下游 FA（Windows ASan）的金丝雀指纹是在 Windows 上捕获的；修复批次后的复验需要
  Windows 实机会话（用户已列入平台复核清单）。若金丝雀再次暴露问题，排查证据链
  （SLABPOP/SLABDEAD/SLABWILD + recent-frees path 标签 + sweep-live 环）将直接
  给出写者栈与释放路径分类。
- 分配器守恒（VERIFY 双级）持续默认在线。
