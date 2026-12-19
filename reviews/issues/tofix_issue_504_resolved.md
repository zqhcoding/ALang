# tofix_issue_504 — coScope.run 复用 spawn 时未消费 spawn 压入的句柄槽

- **对应缺陷单**: `reviews/issues/issue_504_coscope_module_toplevel_hold_20261217.md`
- **状态**: 2026-12-18 开发方修复，待审计方验收

## 根因

`HandleScopeMethod("run")` 复用 `SpawnCoroFromStack(0)` 完成派生：先追加 fn 到调用方操作数栈，期望
spawn 消费后恢复栈平衡。但 `SpawnCoroFromStackImpl` 按 `co` 指令契约在返回前把协程句柄槽压入调用方
操作数栈（`co F()` 的表达式值载体）。方法调用契约只弹 `[obj, args...]` 再压方法自身结果，spawn 的
句柄槽成为游离槽：每次 `sc.run(...)` 净栈效应 +1，弹出记账错位后接收者副本永久留在操作数栈底部。

模块顶层的帧存活到进程结束，滞留的作用域对象经 scopeData 强持有的全部子帧一并不可回收；函数帧内
调用随帧销毁无残留（这正是"模块顶层滞留、函数内不滞留"现象的由来）。`co` 指令路径由契约消费表达式
值，不受影响；`InstCo` 与 `HandleScopeMethod` 是 spawn 漏斗仅有的两个调用方。

## 定位过程（可复用的诊断增强）

- `gc_diag.cc` 反查工具补帧身份输出（`HeapFrameHolderDetail`）：heapFrame 持有者现在报告协程 id、
  生命周期状态、栈深、顶层帧名，以及**具体持有槽位**（retainedClosure / result / resultPinFor /
  openUpvalues / frame[i].stack[j] / vars[j] / names[k] / savedVars[j] / retainedCallable /
  traceLocalHook / captureCell[id]），覆盖与子边遍历一致的全部存储面。reachability-only 边
  （resultWaiters、moduleObject 反向指针）明确不作为持有者报告。
- 该输出直接给出决定性证据：干净探针下持有者为主协程帧 `frame[0].stack[0]`，排除探针自身强引用的
  假象（此前票据里"模块命名空间持有"与"根结构持有"两类即探针 `s = wp.get()` 的镜像与审计实参）。
- 操作数栈逐点插桩（临时，已移除）锁定 +1 错位发生在 spawn 返回之后、方法返回之前。

## 修复内容

- `HandleScopeMethod("run")`：`SpawnCoroFromStack(0)` 成功返回后立即 `PopBack()` 消费 spawn 压入的
  句柄槽。异常路径 spawn 不压槽，弹出只走成功路径。作用域仍经 `data->children` 持有子帧（销毁时
  `UnrefChildSlots/ClearChildSlots` 释放），句柄引用随槽销毁释放，引用计数平衡。

## 验证记录

- 守卫 `tests/gc/test_gc_coscope_module_frame_release.al`：模块顶层与函数帧内两种 `scope.run` 形态
  加 `co` 对照，变量置 void + 搅动 + 两次 full collect 后弱引用升级必须为 void。修复前 RED
  （模块顶层形态 assert 失败），修复后 GREEN。
- 干净探针（模块顶层 run+wait+置 void+搅动）：修复前 `final alive=true`、retainers 反查报操作数栈
  残留；修复后 `final alive=false`、目标即回收。
- 聚焦回归 `bash tests/run.sh --only gc,coroutine,jit --with-suites` 全绿：7 轮 455/455（主轮）、
  单 worker 362/362、强制并行 361/361、stress 190/190、GC 三轮各 89/89；mem_suite 30/30、
  bytecode_dump UT 12/12、SPEC 子套件通过。
