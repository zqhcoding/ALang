# Issue #455: [语言语义/中] 循环体内创建的函数对循环变量的捕获语义未定义且无测试

- **分类**: 语言语义（闭包捕获 / 循环变量绑定，SPEC §5.2.2、§14.5、§6.7）。规范缺口与测试
  缺口；实测行为与现行 SPEC 不冲突（规范未规定该组合），不按缺陷处理。
- **风险**: 中。按条目生成回调的代码（事件处理器、惰性求值、任务闭包）依赖该语义；
  共享槽位形态对写惯逐轮绑定语言的人是静默陷阱，错值不报错。
- **日期**: 2026-12-10
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_455_resolved.md`）。原状态记录：open

## 观测行为（实测）

最小复现（部署版 al，2026-12-10，stdlib only）：

```al
import json

function CollectFromFor() {
    fns = []
    for i : [0, 1, 2] {
        fns.append(function() { return i })
    }
    out = []
    for fn : fns {
        out.append(fn())
    }
    return out
}

function MakeFn(k) {
    return function() { return k }
}

function CollectFromForHelper() {
    fns = []
    for i : [0, 1, 2] {
        fns.append(MakeFn(i))
    }
    out = []
    for fn : fns {
        out.append(fn())
    }
    return out
}

function CollectFromWhile() {
    fns = []
    n = 0
    while n < 3 {
        fns.append(function() { return n })
        n = n + 1
    }
    out = []
    for fn : fns {
        out.append(fn())
    }
    return out
}

<: %"for-in direct:  {json.stringify(CollectFromFor())}\n"
<: %"for-in helper:  {json.stringify(CollectFromForHelper())}\n"
<: %"while direct:   {json.stringify(CollectFromWhile())}\n"
```

```
for-in direct:  [2,2,2]
for-in helper:  [0,1,2]
while direct:   [3,3,3]
```

表现与"闭包共享外层函数为循环变量分配的单个槽位"一致：循环内创建、延后调用的函数
读到的是循环结束时的值（晚期绑定）。把每项的创建挪进一个以参数接收值的函数
（helper 形态，闭包捕获的是函数参数），则得到逐项绑定。

## 规范与测试现状

- SPEC §5.2.2 只定义 for-in 元素绑定的作用域与 `extern` 行为（元素名是局部绑定，
  `extern` 时每轮写回外层），未说明闭包捕获读到哪一轮的值。
- SPEC §14.5 只示例闭包读取外层变量；§6.7 定义写入外层变量需要 `extern`。
- `tests/functions/test_loop_capture.al` 只覆盖：循环内创建当轮调用、循环结束后直接
  读取循环变量、嵌套循环。没有覆盖"多轮创建、延后调用"这一形态。

## 业界参照

两种形态都有主流语言采用：JavaScript 的 `let`（for-of）与 Swift、Kotlin 为逐轮新绑定；
Python 与 JavaScript 的 `var` 为共享绑定。关键不是选哪种，而是定死一种并写清楚，
让错误形态可预期、可测试。

## 需求

由 ALang 侧定夺并写入 SPEC，二选一：

1. 维持共享绑定（现行为）：在 §5.2.2 与 §14.5 显式写明"循环体内创建的函数共享循环
   变量槽位，延后调用读到循环结束时的值"，并把 helper 形态写为推荐写法；
2. 改为逐轮新绑定（仅 for-in 元素名）：对齐 JavaScript `let` / Swift；`while` 计数变量
   是普通局部，维持共享。

## 影响分析

- 选维持共享：纯文档与测试，无实现改动。
- 选逐轮绑定：影响循环体的变量槽位分配（每轮新槽或捕获时复制）与闭包 upvalue 的
  建立时机；需评估与 `extern` 元名写回外层的组合（§5.2.2 既有条款）。

## 验收建议

按定夺结论在 `tests/functions/` 补用例：

1. 多轮创建、延后调用（本单复现用例的三个形态全部钉死）；
2. 嵌套循环中创建闭包；
3. `extern` 元名写回外层绑定与闭包捕获的组合；
4. helper 形态（参数中转）回归；
5. SPEC 增补条款与实现一致。
