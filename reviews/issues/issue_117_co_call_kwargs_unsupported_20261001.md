# Issue #117 — [协程/低] `co` 调用不支持关键字实参（编译期误导性报错）

- **分类**: 协程创建（§13.1）/ 编译器
- **风险**: 低（SPEC §13.1「`co` 接受任意求值为函数的调用表达式」，§6.3 规定调用实参
  含关键字形态。实现 CompileCo 仅按位置编译实参，KwPair 节点落入 CompileKwPair，报
  `keyword argument pair cannot be used as a standalone expression`。该报错与实际原因
  （co 不支持 kwargs）不符，会误导排查方向）
- **日期**: 2026-10-01
- **状态**: resolved（2026-10-01 修复完成，档案见 `tofix_issue_117_resolved.md`：模块级
  函数形态全支持 de-kwargs，其余形态给出编译期引导错误。SPEC §13.1 同步）

## 复现测试用例

- `tests/coroutine/test_co_call_kwargs.al`：覆盖七种形态的正向守卫，3 种模式全部通过
- `tests/coroutine/test_co_call_kwargs_negative.al` + `.expected`：重复提供关键字实参
  时的编译错误用例

## 最小复现

```al
function Double(v) { return v * 2 }
h = co Double(v=21)          # 编译错误：keyword argument pair cannot be used as a standalone expression
```

## 根因方向

`compiler.cc CompileCo` 三个分发分支（原生模块包装/方法调用/普通函数）均以 `CallExprHandler`
逐元素编译实参列表，未处理 `ExprType_KwPair`。普通调用走 `CompileCall` 的 kwargs 通道，
先把名字映射到参数位置，再按位置压栈。修复方向：CompileCo 复用 CompileCall 的 kwargs
解析，或在生成 Inst_Co 之前先做一次名字解析；至少应把关键字实参形态报为明确的引导性错误。

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §13.1（co 接受任意调用表达式）、§6.3（关键字实参）。
