# Issue #117 — [协程/低] `co` 调用不支持关键字实参（编译期误导性报错）

- **分类**: 协程创建（§13.1）/ 编译器
- **风险**: **低**（SPEC §13.1「`co` 接受任意求值为函数的调用表达式」+ §6.3 调用实参含关键字形态；实现 CompileCo 仅按位置编译实参，KwPair 节点落入 CompileKwPair 报 `keyword argument pair cannot be used as a standalone expression`——与实因（co 不支持 kwargs）不符，误导排查方向）
- **日期**: 2026-10-01
- **状态**: resolved（2026-10-01 修复闭环，`tofix_issue_117_resolved.md`：模块级函数形态全支持 de-kwargs，其余形态编译期引导错误；SPEC §13.1 同步）

## 复现测试用例

- `tests/coroutine/test_co_call_kwargs.al`（七形态正向守卫，3 模式全绿）
- `tests/coroutine/test_co_call_kwargs_negative.al` + `.expected`（重复提供编译错误钉）

## 最小复现

```al
function Double(v) { return v * 2 }
h = co Double(v=21)          # 编译错误：keyword argument pair cannot be used as a standalone expression
```

## 根因方向

`compiler.cc CompileCo` 三个分发分支（原生模块包装/方法调用/普通函数）均以 `CallExprHandler`
逐元素编译实参列表，未处理 `ExprType_KwPair`；普通调用走 `CompileCall` 的 kwargs 通道
（名字→参数位映射后按位置压栈）。修复方向：CompileCo 复用 CompileCall 的 kwargs 解析
（或 Inst_Co 前置一次名字解析），至少应将 kw 实参形态报为明确的引导性错误。

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §13.1（co 接受任意调用表达式）、§6.3（关键字实参）。
