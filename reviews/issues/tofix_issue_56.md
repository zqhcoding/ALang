# tofix Issue #56: 故障协程 .result 幂等重抛 + 无人观察语义/状态表现写入 SPEC

- **红方修复**：2026-09-14（按 issue 定案建议 1/2/3 落地）
- **对应 issue**：`issue_56_coro_fault_visibility_20260913.md`（中，协程异常传播契约 + spec-ambiguous A9）
- **状态**：tofix（待蓝军验收）

## 根因（形态 a）

协程故障时（RunCoroSlice 的 catch 块）`hf->result = e.value()` 存入**原始异常值**
且 state 置 DONE。`.result` 属性路径只在 `state != CORO_DONE` 时走
RunCoroUntilDone（重抛可捕获错误）；已 DONE 则直接返回 `coroHf->result`——第二次
访问把原始异常值当返回值交出，幂等性缺失。同病站点：RunCoroUntilDone 对
已完成协程的早退 `return hf->result`（waitGroup/内嵌驱动等路径同样会裸返）。

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/vm/vm.h` | HeapFrame 新增 `faulted`（故障标记）、`faultMessage`（预格式化 `unhandled exception in coroutine: ...`，含嵌套前缀去重）、`faultClassName`（原始异常子类，如 ZeroDivisionError） |
| `lang/c/vm/vm.cc` | ① RunCoroSlice catch 块记录故障三元组；② `.result` 属性路径：DONE 且 faulted → `ThrowCoroFault`（新增私有助手：RuntimeError + className 保留）；③ RunCoroUntilDone 早退路径同规则。原始异常值不再从任何路径作为返回值交出 |
| `A_LANG_SPECIFICATION.md` | §13.2.1 增补「故障协程 .result 幂等可重抛」契约 + 示例；§13.2.3 增补「故障协程表现为 done（五态不变），异常值经 .result 传递」；§13.6 增补「无人观察的故障 = 进程终止（携带原始错误，Go panic 式）」——即定案建议 (b)(c) 的 SPEC 化 |
| `tests/SPEC/13_coroutine/2_handle/1_result/test_coro_result_fault_idempotent.al` | 新增 SPEC 看护：两次 `.result` 均可捕获、消息/类钉测 |
| `tests/SPEC/13_coroutine/2_handle/3_state/test_coro_fault_state.al` | 新增 SPEC 看护：故障协程 state=="done"/done==true，异常经 .result 观察 |

定案建议 (a) 落地为实现修复；(b) 维持「无人观察=进程终止」并写入 §13.6
（现状钉测 `tests/coroutine/test_coro_fault_unobserved_fatal.al` 继续生效）；
(c) 不新增 FAILED 状态值，§13.2.3 明文。注：`waitGroup.wait()` 对故障成员的
行为（调度点浮出、进程终止）属 (b) 语义的一部分，实测修复前后一致（基线复测），
不在本单扩大范围。

## 验证记录（macOS arm64 / Apple M4，2026-09-14）

1. **守卫转正**：`tests/coroutine/test_coro_fault_result_idempotency.al` rc=0
   （第二次 `.result` 重抛）；现状钉 `test_coro_fault_unobserved_fatal.al` 与
   `.expected` 一致（rc=1、silent-victim、协程内位置）。
2. **正交探针**（rc=0）：三次 `.result` 全部可捕获且消息/类一致；正常完成协程
   `.result` 幂等返回值不受影响；SPEC 新看护 2 项。
3. **既有回归**：`test_coro_first_result_catch`、`test_coro_state_matrix`、
   `test_co_done_check`、`test_co_exception`（.expected 匹配）全过。
   全量回归见 `reviews/issues/summary.md` 阶段 5 节。
