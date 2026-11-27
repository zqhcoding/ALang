# tofix_issue_205: REFREC 帧链捕获改用展开器（LTO 无帧指针时沿链读 RA(1)/RA(2) 即崩）（开发方处置）

- **状态**: tofix（落树待验收）
- **处置日期**: 2026-10-26

## 根因（采纳审计方定位）

`RecordRefOp`（lang/c/vm/memdbg.cc）为取调用者地址执行
`__builtin_return_address(1/2)`，即沿帧指针链向上遍历。`f7f420bf` 启用 LTO 后，
ref 助手（GcRef 等 gc.h 内联函数）被克隆为 `.part/.lto_priv`，且 Linux x86_64
-O3 省略帧指针；沿链遍历时读到无效的「帧指针」数值并解引用，得到 fault addr 0x9，VM 构造期
首个 GcRef 即 SIGSEGV（rc=139）。macOS arm64 保留帧指针，因此无恙。

## 修复

- RA(0) 保留 `__builtin_return_address(0)`（在自身帧内读取，始终安全）；
- 深帧（RA(1)/RA(2)）改由 `backtrace()` 展开器捕获：CFI 展开，天然处理
  无帧指针帧；以 RA(0) 在 backtrace 数组中锚定（`bt[anchor] == callerRa`），
  取其后两帧。展开器跳帧（尾调用）时锚点前移仍能对齐；锚点未命中则退化为仅
  RA(0)，符号化输出 (unknown)。失败模式因此从 SIGSEGV 变为信息缺失，这正是
  旧实现缺失的性质。
- 成本：每次 ref op 做一次有界展开（上限 6 帧）。REFREC 本就是现场排查形态
  （AL_MEM_DEBUG 下开启），可接受；与 OVERUNREF 捕获既有的 backtrace 用法一致。
- MSVC 分支维持 `_ReturnAddress()`（RA(0) only），行为不变。

## 连带

同文件 `TraceRefNodeOp` 的 `[REFNODE-BT]` 捕获块在 MSVC 下因 `::backtrace`
无声明编译失败（#209 的连带问题）：补 `#if !defined(_MSC_VER)` 守卫。该捕获属于
AL_REFNODE_TRACE 的现场排查路径，Windows 上不启用。

## 验证

- Linux x86_64 release（权威判据）：`AL_MEM_DEBUG=1 output/bin/al
  tests/gc/mem_suite/src/mem_control.al` rc=0（修复前确定性 rc=139，2ms 内）；
  `AL_REF_REC=0` 对照 rc=0。注：mem_control 50M 迭代在该构建主机 ~63s（#211 性能
  缺陷，非挂起）。
- macOS：mem_control / mem_gc_cycle_basic / test_gc_cycle_round_reclaim
  带 `AL_MEM_DEBUG=1`（+`AL_REF_REC=1`）全 rc=0；聚焦回归 gc/coroutine/
  array/dict/set/class 292+292+167+40 ×4 轮全绿；benchmark 53/53 正确性。
- RA1 可解析判据的说明：真实 dead-object bust 场景下 [REFREC]
  caller 链的符号化核验，待下次现场排查会话补录。捕获机制已改为锚点定位，
  锚点未命中即置空，不存在崩溃风险；两平台自此共用同一捕获路径。

## 问题单

`reviews/issues/issue_205_linux_memdebug_refrec_boot_crash_20261025.md`。
