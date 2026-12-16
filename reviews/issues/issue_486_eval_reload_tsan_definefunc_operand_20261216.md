# 486 — [vm/tsan] eval 与 reload 并发追加时 DefineFunc 读到未发布代码，TSan 构建下约半数 SIGSEGV

- 类别：VM / 代码表并发 / JIT-MN 调度
- 风险：高（崩溃；Release 未复现，TSan 构建下守卫约 50% 崩溃）
- 日期：2026-12-16
- 状态：open（开发方已完成证据收集与二分定位，根因未定）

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

- 守卫在 TSan 构建下无法稳定通过，#479 的验收矩阵中 eval+reload 组合项被阻塞。
- 存储在指令槽内的操作数被改写为任何代码路径都不产生的值，指向内存破坏
  （与本仓库在查的 #445 毒槽写入、#418 walk 岛泄漏同族嫌疑：GC 堆/元数据越界写）。
  指令缓冲区位于 VM 侧普通堆（非 GC slab），破坏源待定位。
- Release 构建未复现，现阶段不影响生产路径，但时序窗口存在。

## 根因方向

1. 首要嫌疑：某处对 `codes_[4].insts[9].offset` 的越界/悬挂写（内存破坏族）。
   候选验证路径：Release-ASan 构建复现（若可复现）、对指令缓冲区设数据观察点、
   LTO 关闭构建以获得符号化栈。
2. 次要嫌疑：eval 追加路径与 reload 追加路径在 `codesAppendMutex_` 之外的某处
   共享了中间状态（追加基址或重映射表），使一次重映射使用了另一个写入方的基址。
   诊断显示 registry 仍为首代 base=4、size=6（首代完整、次代未开始追加），
   若为重映射错位，操作数应来自"尚未存在的第 7 号基址"——与任何单一写入方的
   baseIdx 序列都对不上，故列为次要。
3. 崩溃处理器的 slab 诊断读（EmitCrashTrace）不加锁，属独立的低危问题，
   可在崩溃根因闭环后一并处理（崩溃路径本身已进入终止流程）。

## 复现命令

TSan 构建（macOS arm64 需本地门补丁，见 docs/agents/tsan.md）：

```
PYTHON_BIN=/opt/homebrew/bin/python3 bash build.sh -T
for i in $(seq 1 15); do output/bin/al tests/module/test_module_eval_reload_code_append.al || echo "crash round $i"; done
```

Release 构建下同一守卫多轮通过，不复现；时序敏感，TSan 慢放是当前唯一稳定复现环境。
