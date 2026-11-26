# tofix_issue_117 — `co` 调用关键字实参

- **根因**: CompileCo 三个分发分支（原生模块包装/内建包装/方法调用/普通函数）均以 CallExprHandler
  逐元素编译实参，未处理 ExprType_KwPair：KwPair 节点落入 CompileKwPair 报
  `keyword argument pair cannot be used as a standalone expression`，与实因不符。
- **修复**: ① 模块级函数形态（被调名经 funcNameToCodeIndex_ 可解析）：分离位置/关键字实参，
  复用 `DeKwargsAndEmitArgs` 静态重排（参数名匹配、重复提供、未知名、默认值填补与普通调用 §6.3
  契约一致）后按位置发射 Inst_Co；② 其余形态（方法/属性调用、内建包装、编译期不可解析目标）编译期
  引导性错误 `keyword arguments in a co call require a module-level function`。
- **验证**: 守卫 `tests/coroutine/test_co_call_kwargs.al`（全 kw/混合/重排/默认值/位置/闭包/匿名尾
  七形态）+ `test_co_call_kwargs_negative.al`（重复提供 → parser 的去重报错写入 .expected 固定）；
  方法/内建/未知名三形态实测引导错误；coroutine 类别全绿；test_co_anonymous_forms 无回归。
- **SPEC**: §13.1 增补「关键字实参」段（支持范围 + 限制范围 + 引导文案）。
- **状态**: resolved
