# Issue #76 — `throw` 后接容器字面量：list 形态编译为裸 rethrow，dict 形态误报编译错误

- **分类**: 解析器（ParseThrow 语句边界歧义）
- **风险**: 低-中（list 形态属静默语义错误）
- **日期**: 2026-09-23
- **状态**: resolved（2026-09-27 蓝军验收通过，守卫转正；修复提交见 git log）

## 复现测试用例

- `tests/exception/test_throw_container_literal.al` — **RED 守卫**：`throw [1,2,3]` 必须抛出 list 值本身；当前被编译成裸 rethrow，抛出的是 try 内上一个异常（探针实测 catch 收到 `"sentinel"`）。
- `tests/error/test_throw_dict_literal_compile.al` + `.expected` — **现状钉**：`throw {"k": 1}` 当前编译期报 `invalid type annotation, expected type name: [Literal: int]`（误导性消息），钉住直到修复。

## 现象

1. `throw [1,2,3]` → 编译为 `Inst_Throw -1`（裸重抛）：无在途异常时报 `RuntimeError: rethrow: no active exception`；有在途异常时**静默重抛旧异常**（最危险形态）。
2. `throw {"k": 1}` → 编译期报 `invalid type annotation`（dict 字面量被拆成块 + 块内 `"k": 1` 被误读为注解表达式）。

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §18.1.1（行 12769-12790）：throw 接受任意值。

## 源码证据

- `lang/c/parser/parser.cc:2029-2050` `ParseThrow`：`CurrentToken()->data.sp != SpId_LeftBrace && != SpId_RightBrace` 才解析值表达式——`{`/`}` 被排除是为保护 catch 尾部 `throw }` 裸重抛形态；`[` 未被排除但 list 字面量经 `ParseExpr` 后仍返回 nullptr（待红方进一步定位：疑与后缀调用/下标的语句边界处理相关），同样落入 `MakeThrowStmt(nullptr)` = 裸重抛。
- VM 侧：`lang/c/vm/vm.cc:18456` `InstThrow` offset==-1 分支即上述两种现象的执行语义。

## 危害

- `throw <list 字面量>` 在 try/catch 上下文中静默改变语义（抛错对象），无任何诊断。
- `throw {dict}` 的错误消息指向不存在的类型注解，误导排查。

## 修复建议

ParseThrow 的 `{` 排除仅对 `RightBrace`（`throw }` 裸重抛真正需要的形态）保留；`{` 视为值表达式起点（dict 字面量）。list 形态需排查 `ParseExpr` 在 `throw` 后对 `[` 的处理为何返回空并加语句边界守卫。两形态修复后重写守卫转正。
