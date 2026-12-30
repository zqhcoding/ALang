# tofix_issue_445 — M:N stress 下 DONE 路径帧被并发完成者提前释放的 use-after-poison（#445）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-22 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_445_coro_slice_use_after_poison_stress_20261208.md`

## 根因

唤醒竞争跨队列入队的重复队列条目被另一个 worker 弹出，看到 `CORO_DONE`（原 runner 刚在
DONE 路径开头 `ForceState`）走 `finishPopped` 分支调用 `FinishCoro`，其所有权 `GcUnref`
把引用计数降到 0，帧被释放进 quarantine 毒化；原 runner 继续执行 DONE 路径剩余写入
（`hf->stackDepth = 0`）时命中毒化内存。ASan 构建复现后经 lldb 寄存器取证与反汇编比对
确认：故障写入目标地址 = `*(执行器 currentCoro_) + 0x40`（两次命中 `*(x19+0x940)`，
`+0x608` 与 `onComplete` 成员吻合）。

## 修复内容

`HeapFrame` 新增 `sliceFinishing` 旗标：DONE 转换处置位、DONE 路径结束处清零；
`FinishCoro` 入口在该窗口内让路（`mnParallel_` 门控——窗口只保护跨线程完成者，单执行器
形态在完成线程自身上完成帧，永不竞争窗口）。让路者不认领 exactly-once 门，runner 自己的
post-slice `FinishCoro` 照常完成簿记，不会搁浅。中间形态（给 runner 加完成引用守卫）在
单执行器形态引入回归，已整体撤销并改用窗口旗标方案。

## 守卫

`tests/coroutine/test_co_anonymous_forms.al`（stress 环境 ASan 复现载体，未改动）。

## 验证记录（2026-12-22，ASan arm64 与 Release macOS arm64）

- 复现循环：修复前 stress 下 1/3～1/5 必现中止；修复后同一用例 12+10+8 共 30 次复现循环
  零中止（`AL_CO_SCHED_STRESS=on AL_CO_MN=2 AL_MARK_VERIFY=1`）。
- 扩展矩阵：cancel 窗口竞争、generator 重入取消、channel select 四个 stress 用例各 4 次
  ASan 循环零失败。
- 聚焦套件（Release 构建）：coroutine+gc 七轮 1522/1522 全绿，与改动前基线一致。
- ASan 模式的既有失败面经改动前基线 A/B 证实与本次无关，另立观察项跟踪。

## 审计方验收记录（2026-12-30）

守卫 `tests/coroutine/test_co_anonymous_forms.al` 在默认、单 worker、强制并行、stress 四种调度模式下通过。
