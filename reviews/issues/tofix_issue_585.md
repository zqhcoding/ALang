# tofix_issue_585 — 单参数自递归直接调用指令在帧复用前关闭开上值（#585）

- **状态**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_585_direct_sub_call_frame_reuse_upvalue_20261230.md`

## 根因

`InstCallDirectLocalConstSub`（`lang/c/vm/core/ops/call.cc`）的自递归快路径与 `InstCallDirect` 平行：复用当前帧的 vars 存储并
重置非参数槽，但没有像 #573 的修复那样在复用前关闭当前帧的开上值。`fused.cc` 的两条帧复用返回路径（`InstLoadLocalReturn` 与
`InstBinaryAddReturn`）在恢复 `SavedVars` 之前也没有关闭上值。

## 修复内容

- `InstCallDirectLocalConstSub` 的自递归分支在保存与重置 vars 之前调用 `CloseUpvaluesForFrame`。
- `fused.cc` 的两条帧复用返回路径在恢复 `SavedVars` 之前调用 `CloseUpvaluesForFrame`。

## 守卫

`tests/functions/test_closure_capture_direct_sub_recursion.al`；`tests/functions/test_closure_capture_recursive_frames.al`。

## 验证记录（macOS arm64，release 构建，2026-12-30）

- 守卫通过；JIT 开启与 `-j=disable` 下结果一致。
- 聚焦回归：macOS arm64 release 构建，`tests/run.sh --fresh --only gc,functions,error,class,builtin,list,string,module,json,dict,set,array,cache,coroutine,jit --no-ut --no-mem` 七个模式轮全部通过（主轮、单 worker、强制并行各 865/865，stress 194/194，GC stress、cycle、full 三轮各 92/92）
