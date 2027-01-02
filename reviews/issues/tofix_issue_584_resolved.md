# tofix_issue_584 — cycle 模式下显式环回收把候选引脚计为外部余量（#584）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_584_cycle_mode_explicit_collect_noop_20261230.md`

## 根因

发现单的根因方向（显式轮次不做新生对象修剪）与代码不符：`ExplicitCycleRound` 经 `CycleRoundHead` 已执行 `PruneNewborns`。
真实原因在候选引脚的记账。cycle 模式下，环成员在引用计数下降时各带一个收集器候选引脚（`kCandidateFlag`，引用计数在环内
引用之外多 1）。显式轮次把未标记对象一律登记为不带引脚的种子（`CandidateEntry{h, epoch, 0, false}`），试探删除的存活判定
只对 `entry.pinned` 的种子执行 `rc -= 1`，于是成员的候选引脚被当作来自外部的引用，`rc - internalIn` 等于 1，整座岛被判为存活。
自动候选轮次运行过一次之后引脚才被释放，这解释了负载重的机器上偶尔得到 freed 2 的现象。

## 修复内容

`lang/c/vm/gc_cycle.cc` 的 `ExplicitCycleRound`：未标记且带 `kCandidateFlag` 的对象以带引脚的种子进入（`pinned = true`，
代际取 `CandidateGenOf(h)`），其余未标记对象仍为不带引脚的种子。带引脚的种子沿用自动候选轮次的记账：引脚不计入存活判定，
岛的交叉校验期望该引脚，收尾时释放；候选队列中同一对象的旧条目在其后的自动轮次里因标志已清而被跳过。

## 守卫

`tests/gc/test_gc_cycle_mode_explicit_collect.al`；`tests/SPEC/17_memory_governance/4_explicit_break/test_explicit_break.al`。

## 验证记录（macOS arm64，release 构建，2026-12-30）

- 两个守卫在 `AL_GC_MODE` 为 rc、cycle、full 三种模式下均通过；修复前 cycle 模式下均判负。
- 聚焦回归：macOS arm64 release 构建，`tests/run.sh --fresh --only gc,functions,error,class,builtin,list,string,module,json,dict,set,array,cache,coroutine,jit --no-ut --no-mem` 七个模式轮全部通过（主轮、单 worker、强制并行各 865/865，stress 194/194，GC stress、cycle、full 三轮各 92/92）

## 审计方验收记录（2027-01-02）

macOS arm64 修复前后对照：`AL_GC_MODE=cycle` 下 `tests/gc/test_gc_cycle_mode_explicit_collect.al` 在基线构建 `8bbf8df53` 三次运行都在
第 29 行判负，当前构建三次通过。Linux x86_64 ASan 构建上四种环境都没有 sanitizer 报告；守卫在三平台套件运行的每一轮通过。
