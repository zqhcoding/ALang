# 486 — [vm/tsan] eval 与 reload 并发追加时 DefineFunc 读到未发布代码，TSan 构建下约半数 SIGSEGV

- 类别：VM / 代码表并发 / JIT-MN 调度
- 风险：高（崩溃；Release 未复现，TSan 构建下守卫约 50% 崩溃）
- 日期：2026-12-16
- 状态: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_486_resolved.md`）。原状态记录：tofix（2026-12-17 开发方定位根因并修复，TSan 验证 20/20 通过，待审计方验收）

## 现象（实测）

TSan 构建（macOS arm64，本地门补丁）下运行守卫
`tests/module/test_module_eval_reload_code_append.al`（eval 协程 40 轮 + reload 协程 25 轮并发），
连续多次运行中约一半以 SIGSEGV 终止。崩溃点固定：

```
InstDefineFunc+0x16c → std::vector<std::string>::empty()（func.freeVarNames）
fault addr = 0x32B0
```

临时诊断（会话内已移除）捕获到崩溃现场的确切状态：

```
[DIAG] InstDefineFunc bad operand offset=8 size=6 chunkAlive=1 frameCode=4 pc=10 frameDepth=3
[DIAG] frameStackSize=32 frameDepth=3
[DIAG]   frame[0] code=0 pc=0 modPtr=<entry module>
[DIAG]   frame[1] code=2 pc=1 modPtr=<entry module>
[DIAG]   frame[2] code=4 pc=10 modPtr=<fixture namespace>
[DIAG]   lastInst code=4 pc=9 kind=27 offset=8
[DIAG]   registry 'concurrent_import_fixture' -> base 4
```

- `codes_` 已发布长度 = 6（入口 4 个代码 + fixture 首代 2 个：module=4、Visit=5）。
- 正在执行的是 fixture 首代 module 代码（code=4）pc=9 的 DefineFunc。
- 该指令槽内存储的操作数为 **8**——任何代码路径都不应产生该值：
  编译期操作数为 1（Visit 的本地索引），LoadModuleCodes 深拷贝重映射加 baseIdx=4 应得 5。
- 读 `codes()[8]` 等于越过已构造元素读 chunk 内未构造槽位
  （`sizeof(Code)=1536`，`offsetof(Code,freeVarNames)=688`：8×1536+688 = 0x32B0，与 fault addr 精确吻合），
  读出的 `freeVarNames` 向量为垃圾指针，`empty()` 解引用即 SIGSEGV。

附带的 TSan 报告（崩溃处理路径）为次生噪声：崩溃触发 `AlangSigSegvHandler` →
`SlabAllocator::EmitCrashTrace()` 在不持 slab 锁的情况下读 slab 元数据，
与工作线程 `Refill/CarveNewSlot`（持锁写）构成读写竞争报告。崩溃本身先于该报告。

## 二分结果（同一 TSan 构建）

| 形态 | 结果 |
|---|---|
| 仅 eval 工作者（40 轮 eval，无 reload）×10 | 10/10 通过 |
| 仅 reload 工作者（25 轮 reload，无 eval）×10 | 10/10 通过 |
| `test_module_concurrent_import.al` ×10 | 10/10 通过 |
| `tests/basic/test_eval_complex.al` / `test_eval.al` ×10 各 | 全部通过 |
| `test_co_module_race_family.al` ×5 | 5/5 通过 |
| 完整守卫（eval+reload 并发） | 约 50% SIGSEGV |
| 完整守卫，撤除 eval 第 3 步 flat 表重建调用后 | 仍约 40% SIGSEGV（与该调用无关） |
| Release 构建（全量门 r3 并行轮 + module 聚焦双轮 + 修复后复验） | 全部通过，未复现 |

会话内已修复的伴随缺陷（不属于本票根因，但同批验证）：
1. parser 的全局 AST 池（`gExprPool`/`gStmtPool`）在 eval 与 reload 两个编译路径并发时
   报数据竞争（`vector::emplace_back` / `ClearExprPool`）——已改为 thread_local。
2. eval 第 3 步符号合并后入口代码扁平表不重建导致
   `tests/basic/test_eval_complex.al` 的 exec/eval 嵌套用例 NameError——已恢复重建
   （详见 `tofix_issue_479.md` 补遗二）。

## 影响

- 守卫在 TSan 构建下无法稳定通过，#479 的验收矩阵中 eval+reload 组合项被阻塞
  （修复后解除）。
- 操作数被二次重映射改写后，执行方读到未发布代码槽位并 SIGSEGV；同一竞争在
  release 构建同样存在（时序窗口内同样会改写操作数），只是从未在测试时序中命中，
  属真实缺陷而非仅诊断噪声。
- 崩溃处理器的 slab 诊断读（EmitCrashTrace）不加锁，属独立的低危问题（崩溃路径
  本身已进入终止流程），不随本票闭环。

## 根因（2026-12-17 定位，开发方）

不是内存破坏，是 eval 追加路径的**重映射范围竞争**，与本仓库在查的 #445/#418 无关。

`EvalOrExec` 的发布块（持有 `codesAppendMutex_`）在追加自身代码、发布缓存后**释放锁**，
第 3 步符号合并与第 4 步操作数重映射（DefineFunc/DefineGraph/DefineClass/EnterBlock
加 baseIdx、CallDirect 系列换算）在锁外执行，且第 4 步的循环上界在锁外**重新读取**
`codes_.size()`。当并发写入方（fixture 首次 import、reload 次代追加、另一条 eval）
恰好在这个窗口追加代码时，循环范围被拉长到别人的新鲜代码段上，把这些代码**已经
按其自身 baseIdx 重映射过的操作数再加一次本条 eval 的 baseIdx**。

与诊断的精确对账（所有数字吻合）：

- 入口模块 3 个代码（body=0、EvalWorker=1、ReloadWorker=2，诊断 frame[1] code=2 pc=1
  即 ReloadWorker 停在 import 语句上）。
- eval 首轮（单表达式，1 个代码）先追加，baseIdx=3（代码 3）。
- fixture 首次 import 并发追加 2 个代码：module=4、Visit=5（registry fixture→base 4，
  已发布长度 6，全部与诊断一致）。
- eval 第 4 步在锁外重读 `codes_.size()`=6，循环范围 [3,6)：把 fixture 两个代码的
  操作数再加 baseIdx=3。fixture body（code 4）的 DefineFunc 操作数 5（=base 4+本地 1）
  被二次重映射为 **8**——正是诊断测到的"任何代码路径都不应产生的值"。
- 首代 body 随后执行 pc=9 的 DefineFunc，读 `codes_[8]` 越过已发布长度 6，
  `sizeof(Code)=1536`、`offsetof(Code,freeVarNames)=688`：8×1536+688 = 0x32B0，
  与 fault addr 精确吻合。

窗口解释了全部二分结果：仅 eval、仅 reload、concurrent_import、race_family 都没有
"另一写入方恰好落进窗口"的配对，全部通过；组合形态在 TSan 慢放下窗口宽度足以
约半数命中；Release 时序从未命中。撤除 eval 第 3 步 flat 表重建调用不影响该窗口，
与当时的观察一致。

次要嫌疑 2（共享中间状态导致重映射错位）的方向正确，当时的算术前提有误：
"操作数应来自尚未存在的第 7 号基址"不成立——二次重映射加的是本条 eval 自己的
baseIdx=3（它真实存在），叠加在 fixture 自身正确的 +4 之上得到 8。

## 修复（2026-12-17，开发方）

第 3 步符号合并与第 4 步操作数重映射整体移入发布块的 `codesAppendMutex_` 持有期内
（与第 2 步追加、缓存发布同一临界区）。锁内 `codes_.size()-baseIdx` 恰为本条 eval
的追加数量，循环范围不再可能覆盖其他写入方的代码；第 3 步对入口符号池的解锁增长
也不再与并发 `InternCodeSymbols` 读者竞争同一 vector 的重分配。锁序不变
（append → lazyCache，InternCodeSymbols 递归重入）；临界区只含内存操作，无用户代码。
缓存的 eval 代码不受影响（命中路径本就跳过第 3/4 步， resident 代码携带最终偏移）。

## TSan 验证（2026-12-17，开发方自验）

修复后 TSan 构建（macOS arm64，本地门补丁）：
组合守卫 `tests/module/test_module_eval_reload_code_append.al` 连续 20 轮全部通过
（修复前约 50% SIGSEGV）；`test_module_concurrent_import.al`、
`tests/basic/test_eval_complex.al`、`tests/basic/test_eval.al`、
`test_co_module_race_family.al` 各 5 轮全部通过，无数据竞争报告。
Release 构建同一守卫通过。

## 复现命令

TSan 构建（macOS arm64 需本地门补丁，见 docs/agents/tsan.md）：

```
PYTHON_BIN=/opt/homebrew/bin/python3 bash build.sh -T
for i in $(seq 1 15); do output/bin/al tests/module/test_module_eval_reload_code_append.al || echo "crash round $i"; done
```

Release 构建下同一守卫多轮通过，不复现；时序敏感，TSan 慢放是当前唯一稳定复现环境。
