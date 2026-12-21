# Issue #502: [语言运行时/中] JIT 构造路径不包装 weak 属性，弱引用静默失效

- **分类**: 语言运行时（JIT / 对象构造；弱引用机制正确性）。
- **风险**: 中。解释路径弱、JIT 路径强的行为分裂，弱引用出路在热点代码下静默失效且无提示。
- **日期**: 2026-12-17
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_502_resolved.md`）。原状态记录：tofix（2026-12-17 开发方修复，待审计方验收。修复记录见 `reviews/issues/tofix_issue_502.md`）

## 现象

解释路径构造对象时对声明为 `weak` 的属性做弱包装（`lang/c/vm/core/ops/class_ops.cc:965-972`）；
JIT 的 `JitNewObject` 把帧变量直接移入属性槽，没有包装（`lang/c/jit/jit_runtime.cc:609-612`）。
JIT 记录器允许对象实参进入该路径（`lang/c/jit/trace_recorder.cc:2975-2985`），因此在被编译的循环里
构造 `Holder(target)` 形态时，`weak` 属性会变成强持有，目标不释放。

现有守卫 `tests/gc/test_gc_weak_attr.al` 在循环外构造，未覆盖该路径；实际触发条件与行为需先写守卫
实测确认。

## 影响

- 同一段代码在解释与 JIT 下的弱引用语义不同。
- 开发者按规范使用 `weak` 破环，在 JIT 热点下不生效且无任何报错。

## 修复方向

`JitNewObject` 对声明为 `weak` 的属性走与解释路径相同的包装；守卫放在循环内构造并断言目标可释放。
