# tofix_issue_149 — 多继承下裸方法调用不沿兄弟分支解析（NameError）

- **根因**: 方法内裸调用的静态解析（优先级 #4）只查外围类自身的成员集
  `classMethodNames/classAttrNames`（单链祖先在类完成时合并进来，单继承正常）。
  多继承兄弟分支（`class Thing(Mixin, WidgetBase)`，Mixin 方法内裸调
  `Invalidate()`，方法定义在 WidgetBase）对 Mixin 的编译期视图**静态不可见**：
  编译器落穿到乐观的 `LoadGlobal + DoCall`，运行期 NameError；同调用的
  `this.Invalidate()` 走实例动态派发完全正常。违反 SPEC §7.5.7 等价性。
- **修复**（`55f15757`，`lang/c/compiler/compiler.cc`）: 未绑定被调者的终态
  fallback（"Call undefined function" 分支）内加最后回落：当前代码是方法
  （CodeFunction + `this` 可用）且名字**不在** `moduleTopLevelNames_`
  （AST 预收集的模块级绑定名，含后文定义——无模块绑定时原 LoadGlobal 必然
  运行期 NameError）时，改为 `LoadLocal this + CallMethodImm/CallMethodKw`
  动态派发，实例方法表（MRO）裁决；派发 miss 与 `this.` miss 同形失败。
  模块函数优先级保持（moduleTopLevelNames_ 命中仍走 LoadGlobal）。
- **验证**: 守卫 `tests/class/test_class_mi_sibling_bare_call.al`
  RED → GREEN（`th.ScrollTo()` 返回 "invalidated"）；win-host 实机通过；
  聚焦回归 class/basic/functions/control_flow/module/exception/error/parser
  通过；模块函数/内置函数解析优先级回归（method_shadows_intrinsic 等）无变化。
- **状态**: resolved（2026-10-08，兼任红蓝，全量门禁见 plan.md 7.7）
