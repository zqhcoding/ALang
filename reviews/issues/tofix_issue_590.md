# tofix_issue_590 — clear 交出的子容器脱离继承的观察器（#590）

- **状态**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_590_container_observe_clear_no_detach_20261230.md`

## SPEC 定论

clear 与 pop、remove 同规则：一次交出全部子容器，每个子容器从该容器继承的观察器随交付脱离。SPEC §12.4 中英文已写入该规则
（中文版 `pop` / `remove` / `clear` 条目，英文版两处对应条目）。

## 修复内容

`lang/c/vm/core/builtin/list_methods.cc` 与 `dict_methods.cc` 的 `clear` 分支在清空之前对每个作为容器的元素调用
`DetachObserversFromChild`，仍然只发出一次 `clear` 事件。

## 守卫

`tests/list/test_container_observe_clear_detach.al`；`tests/dict/test_container_observe_detach_ghost.al`。

## 验证记录（macOS arm64，release 构建，2026-12-30）

守卫通过。聚焦回归：macOS arm64 release 构建，`tests/run.sh --fresh --only gc,functions,error,class,builtin,list,string,module,json,dict,set,array,cache,coroutine,jit --no-ut --no-mem` 七个模式轮全部通过（主轮、单 worker、强制并行各 865/865，stress 194/194，GC stress、cycle、full 三轮各 92/92）
