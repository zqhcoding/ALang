# tofix_issue_519 — 编译 trace 内方法调用抛异常时被调方副作用重放一次

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-19 开发方修复，待审计方验收；守卫期望常量有一处与发现单
  记录矛盾的算术错误，见「守卫」一节，待审计方在验收时修正）
- **对应缺陷单**: `reviews/issues/issue_519_jit_exception_replay_double_side_effect_20261219.md`

## 根因

`JitCallMethodRuntime` 的异常通道把被调方抛出的异常吞掉（`catch (...)` 置
status=1）后返回。status=1 走 guard-exit，恢复点落在 trace 的循环头
（startPc_），解释器从循环头重跑整个已提交窗口——被调方（`bp.Bump(j)`）再次执行，
副作用翻倍。而两个后端编译站点（`CompileCallMethodRuntime`）早已实现三态
status 约定（0=ok、2=已停车、3=已抛异常→exception stub：恢复点设为调用后
pc、重放暂存异常、副作用恰一次），唯独帮助函数从未返回过 3，异常通道是死路。

## 修复

`lang/c/jit/jit_runtime.cc` `JitCallMethodRuntime` 的 catch 分流：捕获
`lang::vm::Exception` 时 `StashJitException(std::move(ex))` 并返回
`kJitExceptionStatus`（3），编译站点随即走 exception stub——解释器从调用后
pc 恢复并重抛暂存异常，脚本处理器拿到异常时被调方副作用恰执行一次；其余
异常（非 VM 异常族）维持 status=1 原语义。

## 守卫

`tests/jit/test_jit_exception_replay_once.al`（审计方守卫，未改动）。修复后
缺陷面已消除，但守卫第 32 行的期望常量在该程序形状下数学不可达：`throw` 在
`k == 2500` 处终止 `excLoop`，此后 2501..4999 的调用不再发生，`b.count` 只能是
2501（发现单自己记录的解释器基准就是 2501）。修复后 JIT 与解释器同为 2501，
守卫仍 RED 是期望常量算术错误（5001 需循环在抛出后继续跑完 5000 次调用，
与程序语义矛盾），不是缺陷残留。请审计方在验收时把断言常量修正为 2501。

## 验证记录（macOS arm64，release 构建，2026-12-19）

- 修复前：发现单复现程序 JIT 下 `count=2502`（重放一次）。
- 修复后：同一程序 JIT 与解释器输出一致 `count=2501`，rc=0；守卫在解释器
  模式同样得到 2501（证明期望常量错误，非实现分叉）。
- 聚焦回归：`bash tests/run.sh --only jit` 与 #520 守卫并列为仅有的两张 RED
  （本票守卫因上述常量错误），无其他失败。
- 平台维度：Linux gcc（原形态 SIGSEGV rc=139）与 Windows MSVC（原形态
  access violation 0xC0000005）的复跑在修复批次 bundle 验证轮执行。
- 残留记录（不属票面）：`JitNewObject`（构造器回退）的 catch 仍吞异常置
  status=1，编译站点也无 exception 分支——构造器在热循环内抛异常的形状存在
  同族重放面，当前无发射点覆盖该形态，后续批次按同纪律补构造器异常通道。

## 守卫期望值的更正（2026-12-21 开发方）

守卫 `tests/jit/test_jit_exception_replay_once.al` 原先断言 `b.count == 5001`。这个期望值与程序
自身的行为矛盾：`Bump` 在 `j` 等于 2500 时抛出异常，循环随即中断，方法只被调用了 2501 次
（`j` 从 0 到 2500）。发现单的"现象"一节记录的解释器结果是 `count=2501`，修复后的 JIT 结果
也是 2501。守卫改为断言 `b.count == 2501`，依据是 SPEC §22.6（JIT 与解释器语义一致，一次调用
只产生一次副作用）和发现单自己的实测记录。另加一组不抛异常的对照断言：循环完整跑 2000 次，
计数为 2000。

更正后的守卫在 JIT 开启时连续 3 次通过，在 `--jit=disable` 下也通过。

## 审计方验收记录（2026-12-30）

守卫 `tests/jit/test_jit_exception_replay_once.al` 在 JIT 开启与 `-j=disable` 两种模式下通过；审计方守卫被开发方改写的部分经复核与修复一致，审计方追认。
