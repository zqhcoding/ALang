# Issue #504: [语言运行时/中] 模块顶层 coScope.run 后作用域对象疑似保留到进程结束

- **分类**: 语言运行时（GC / 操作数栈残留）。
- **风险**: 中。模块顶层 `scope.run(...)` 每调用一次在模块帧操作数栈底部滞留一个槽位，把作用域对象
  钉到进程结束；作用域对象连带其 scopeData 强持有的全部子帧都不可回收，任何模式的显式 collect 都
  释放不了。函数帧内调用不受影响（帧随函数返回销毁，残留随帧消亡）。
- **日期**: 2026-12-17
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_504_resolved.md`）。原状态记录：tofix（2026-12-18 开发方定位并修复，待审计方验收。修复记录见
  `reviews/issues/tofix_issue_504.md`）

## 现象

开发方本次会话的探针报告：`scope = coScope(); scope.run(...)` 写在模块顶层时，把模块变量置 void 并
搅动分配后，作用域对象与已完成的子帧仍然存活；`gc.collect("cycle")` 与 `gc.collect("full")` 报
释放为零；rc 与 cycle 模式、三种 M:N 形态、关闭 JIT、单执行器下均可复现；`run` 放进函数调用则无此
现象；`AL_FRAME_LEAK_SCAN=1` 报退出时无泄漏帧，说明持有者在进程收尾时释放，属于运行期持有而非终局
泄漏；`gc.auditObject` 只报"根结构命名了目标"，未定位到具体根。

2026-12-17 的最小化尝试（单子帧、立即返回、两次显式 full collect 后测 live 差）只得到 +2 的差值，
未能稳定复现该现象。已知相关结构：coScope 的作用域数据强持有每个子帧直到作用域对象销毁
（`lang/c/vm/core/sync/lock.cc:371-381`，`lang/c/vm/gc_destroy.cc:306-313` 释放）。

## 处置

先固化最小复现（多子帧、子帧让出或停放等形态逐个尝试），再定位持有者并定性：运行期持有的合理性
与解除时机。若最终无法复现，在本单记录实测结果后按 non-issue 关闭。

## 影响

- 若属实：顶层驱动协程作用域的长驻程序中，已完成的工作帧持续占用。
- 该持有者不在已知根清单内，定位结果可能牵出新的根类别。

## 诊断记录（2026-12-18，gc.retainers 反查）

最小化探针（模块顶层 `scope.run(fn)` + `wait()` + `scope = void` + 搅动）复核了滞留：作用域对象经
弱引用仍可升级（存活），`gc.retainers` 反查（两步协议）报告 refcount=4、expectedIn=4，持有者三类：

1. `heap: heapFrame@...`——一个堆帧持有作用域；
2. `heap: <脚本>@...`——脚本模块命名空间对象持有作用域；
3. `root:`——某个根结构（帧栈 / 调度队列 / 模块缓存 / 临时根）命名目标。

排查结论：

- **模块变量与 attrs 镜像排除**：`scope = 0`（真实存储，走 StoreLocal 的模块同步分支）不释放；
  `scope = void` 与 ClearSlot 的模块同步实验（帧清除时同步 attrs）都不改变持有者集合。变量的两个
  记账单位不是滞留来源。
- **已完成子帧排除**：子帧完成时执行栈清空（slice.cc 的 DONE 路径），FRAMELEAK 扫描显示泄漏的完成
  帧自身"gc-object slot holders total=0"——完成子帧不持有作用域，且其地址与反查到的 heapFrame 不同。
- **in-function 对照**（另一会话实测）：`run` 在函数帧内调用时不滞留，即便作用域存入模块变量。
- **附带发现**：模块级定义的捕获闭包在无协程场景下同样滞留（与 #504 同族），且 callable 不可被
  `gc.retainers`/`gc.auditObject` 审计（诊断工具只接受 GC 管理对象）——持有者定位需要 callable 感知的
  反查与帧身份输出（heapFrame 持有者目前只报地址不报帧身份）。

## 下一步

1. 反查工具补 callable 目标与帧身份（frame 的 code 名与状态）输出，再定位 heapFrame 持有者与模块
   命名空间的持有边。
2. 结合"模块顶层 vs 函数帧内"的唯一差异（子协程根帧的模块全局拷贝发生在两个入口），核对
   RunCoroUntilDone 驱动路径与 slice 驱动路径在完成清理上的差异。

## 定位记录（2026-12-18，帧身份反查 + 操作数栈插桩）

反查工具补帧身份输出后（`gc_diag.cc` 的 `HeapFrameHolderDetail`：生命周期状态、协程 id、栈深、
具体持有槽位），干净探针（模块顶层 `scope.run(fn)` + `scope = void` + 搅动，目标只在检查函数帧内
经弱引用升级取得）给出决定性持有者：`heapFrame id=1 state=WAITING frames=2 stackSize=1 [0]=object
holds frame[0].stack[0]`——持有者是主协程帧，作用域对象位于**模块帧操作数栈位置 0**。此前的"模块
命名空间持有"与"根结构持有"两类均为探针自身强引用（`s = wp.get()` 的模块变量镜像与审计调用实参）
造成的假象；refcount=2 与反查边数一致。

操作数栈插桩（临时 stderr 追踪，已移除）逐步锁定：

- `scope.run` 经 `InstCallMethodImm` 的 scopeData 分派进入 `HandleScopeMethod`，入口栈
  `[scope, fn]`（2 槽）。
- `HandleScopeMethod("run")` 追加 fn 后调用 `SpawnCoroFromStack(0)`；spawn 消费追加的 fn 后按 `co`
  指令契约**再压入一个协程句柄槽**（spawn.cc 的 `stack.EmplaceBack(coroSlot)`，是 `co F()` 表达式
  值的载体）。返回时栈 3 槽。
- 方法调用完成路径只弹 `argsSize+1`（2 槽）再压入方法自身结果——spawn 的句柄槽成为游离槽，弹出
  记账整体错位，接收者副本永久留在栈底。净栈效应 +1 与分派器假定的 0 不符。

## 根因与修复方向

`HandleScopeMethod("run")` 复用 `SpawnCoroFromStack` 时未消费 spawn 压入的句柄槽。修复：spawn
成功返回后立即弹出该槽（异常路径 spawn 不压槽，弹出只走成功路径）；`co` 指令路径按契约消费表达式
值，不受影响。详见 `reviews/issues/tofix_issue_504.md`。
