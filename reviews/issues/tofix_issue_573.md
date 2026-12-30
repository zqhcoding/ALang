# tofix_issue_573 — 自递归帧复用前关闭开上值，兄弟路径补齐（#573）

- **状态**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_573_closure_capture_recursive_frames_20261225.md`

## 根因

`InstCallDirect` 的自递归快路径复用当前帧的 vars 存储而不关闭其开上值，递归帧的重置与写入穿透既有闭包的别名。
首轮修复（`91a164d0b`）在 `InstCallDirect` 的调用前与 `InstReturnVal` 的返回路径上关闭开上值；审计方验收时发现单参数自递归
`V(n - 1)` 编译到的 `InstCallDirectLocalConstSub` 与 `fused.cc` 的两条帧复用返回路径没有覆盖（另立 #585）。

## 修复内容

#585 的修复补齐了这三处：`InstCallDirectLocalConstSub` 的自递归分支，以及 `InstLoadLocalReturn` 与 `InstBinaryAddReturn` 的
帧复用返回路径，都在复用或恢复之前调用 `CloseUpvaluesForFrame`。

## 守卫

`tests/functions/test_closure_capture_recursive_frames.al`；`tests/functions/test_closure_capture_direct_sub_recursion.al`。

## 验证记录（macOS arm64，release 构建，2026-12-30）

两个守卫通过。聚焦回归：macOS arm64 release 构建，`tests/run.sh --fresh --only gc,functions,error,class,builtin,list,string,module,json,dict,set,array,cache,coroutine,jit --no-ut --no-mem` 七个模式轮全部通过（主轮、单 worker、强制并行各 865/865，stress 194/194，GC stress、cycle、full 三轮各 92/92）
