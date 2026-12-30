# Issue #526: [compiler·中高] 循环体内的函数定义不参与前向捕获回填与逐轮重绑

- 类别：编译器正确性
- 风险：中高（运行期 NameError；跨轮读到错误轮次的绑定）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-20 开发方修复完成，待审计方验收；修复记录见 reviews/issues/tofix_issue_526.md）

## 现象（实测，macOS arm64 release）

```al
function Build() {
    fns = []
    for i : range(2) {
        fns.append(function() { return H() })
        function H() { return i * 10 }
    }
    return fns
}
fns = Build()
print(str(fns[0]()))
```

实测：`[AL3001] NameError: undefined module symbol 'H'`（运行期，栈顶 `__anon_2`）——闭包先于函数定义创建，`H` 不在前向捕获预扫描集合（`ScanForwardLocalNamesStmt` 的 default 分支排除 `StmtType_Function`），落 deferred LoadName 按名运行时搜索，在循环体帧上下文失灵。同一形状放到非循环体内则正常。

第二个形状：前一轮以赋值绑定同名、本轮用 `function H` 重绑时，所有闭包共享最后一轮的 H（赋值形式对照为逐轮隔离）——函数定义绑定不经 `RegisterBlockOwned`，逐轮 block-owned 语义缺失。

## 复现测试用例

`tests/control_flow/test_loop_function_def_capture.al`（守卫已写入仓库，当前 RED：`NameError: undefined module symbol 'H'`）。

## SPEC 引用

§3.4（块级作用域与逐轮绑定——绑定站点三形态应同语义）；§5.2.2（循环捕获）。

## 源码证据

`lang/c/compiler/symbols.cc:334-382`（前向扫描排除 Function）；`lang/c/compiler/stmt_assign.cc:1504-1510`（函数定义经 AddSymbol 注册、不入 RegisterBlockOwned）；`compiler.h:789-830`（回填点）。

## 影响

循环内定义回调函数（事件注册、任务工厂）的常见写法第一轮即 NameError；重绑形状静默错值。#455 的逐轮绑定契约对"赋值"成立、对"函数定义"不成立。

## 修复方向

前向捕获预扫描纳入函数定义语句；函数定义绑定登记进 RegisterBlockOwned（逐轮失效/重建），与赋值绑定同纪律；deferred LoadName 对循环体帧上下文补定义槽查找。
