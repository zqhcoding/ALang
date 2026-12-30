# tofix_issue_531 — reload 逐代累积 exit handler

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-20 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_531_reload_exit_handler_accumulation_20261219.md`

## 根因

`registerExitHandler` 把闭包无差别追加进 `exitHandlers_`，登记不带任何归属标记；
`ReloadModule` 重跑模块体时命名空间状态有快照回滚，而退出钩子登记在快照之外——
上一代模块体登记的闭包永不撤销，每次 reload 多一次退出调用（守卫实测 2 次起）。

## 修复（`lang/c/vm/`）

1. **登记带归属**（`vm.h`、`intrinsics.cc`）：`ExitHandlerEntry{fn, ownerNs, nsGen}`——
   登记时从最内层 `CodeModule` 帧取该模块的命名空间对象（重载间稳定不变）与当前
   体执行代次；不在模块体层的登记（用户代码、函数体内）`ownerNs == nullptr`，
   永不撤销。`nsGen` 由 `exitHandlerGenByNs_` 按命名空间维护。
2. **重载代次撤销**（`import.cc` `ReloadModule`）：重跑模块体前
   `RevokeExitHandlersForNs(ns, UINT64_MAX)` 撤销该命名空间名下的全部登记（此时
   必为上一代体的登记），随后代次计数 +1——重跑的登记替换而非累积。
3. **失败回滚撤销**（`import.cc` `RollbackReloadBody`）：重跑失败的体在回滚时撤销
   失败那次执行登记的条目（gen 计数随回滚递减），与命名空间快照回滚同一笔账。
4. 根遍历（`gc_root_walk.h`）与 `RunExitHandlers` 同步改用条目的 fn 槽。

## 守卫

`tests/module/hotreload/test_hot_reload_exit_handler_dedup.al`（审计方守卫，未改动）：
自子进程模式，lib 模块体登记 + 一次 reload，断言退出时恰一次 `EH`。

## 规范

`SPEC_zh.md` 与 `SPEC_en.md` §15.2 模块热重载补段：模块体层的 `registerExitHandler`
随代次撤销（重载替换、失败回滚撤销、非模块体层登记不受影响）。

## 验证记录（macOS arm64，release 构建，2026-12-20）

- 守卫修复前 RED（2 次调用）、修复后 PASS。
- module 类目聚焦套件 `--fresh` 六轮全绿（module + hotreload，含既有 reload/fault
  isolation/class deletion/SPEC reload 用例）。
- 语义面：重跑成功后旧代闭包不滞留（条目随撤销移除，根遍历不再钉住旧闭包）；
  用户代码层登记不受 reload 影响（ownerNs 为空直接跳过撤销）。

## 待审计方

- 两台远端主机的 module 类目复跑在修复批次 bundle 验证轮执行。

## 平台维度（2026-12-20，Windows 实机轮）

Windows 主机（MSVC x64，bundle b3 = `555a92ac5`）构建 rc=0；守卫直跑：
`test_hot_reload_exit_handler_dedup.al` PASS、`test_import_failed_exit_handler.al`
PASS、#522 的 `test_exit_handler_spawn_scheduler.al` PASS（撤销机制与延迟派发共存的
回归面）、#525 的 `test_co_channel_select_orphan_order.al` PASS、
`test_gc_weak_attr_reflection_parity.al` PASS、`test_fs_watch_multi.al` PASS、
dict 胶水守卫 PASS——撤销面未破坏同批已验的守卫面。

## 审计方验收记录（2026-12-30）

守卫 `tests/module/hotreload/test_hot_reload_exit_handler_dedup.al` 在四种调度模式下通过。
