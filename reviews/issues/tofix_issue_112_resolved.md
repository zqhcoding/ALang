# tofix_issue_112: 自引用闭包错误绑定到模块符号（编译器作用域/调用解析）

- **根因**（两层叠加）:
  1. 绑定的时机: CompileAssign 先编译 RHS，之后才把赋值目标登记为局部变量。于是 RHS 里（包括它创建的闭包里）
     对目标的引用在编译期被归类成模块符号。
  2. 调用解析的优先级: 调用路径（`mk(n-1)` 走 Call 分支，不走 CompileName）把模块 global 分支排在
     scope-chain（父函数局部 upvalue）之前。这违反 CompileName 读取路径已经实现的 LEGB 顺序，
     FindSymbolInScopeChain 自己的注释就写着 "parent-function variables shadow module-level globals"。
- **修复**（ed49509 + affa2c65）:
  - 预绑定: 在编译 RHS 之前，先把赋值目标登记为当前函数的局部（`AddSymbol` 加 localDeclNames），这样 RHS 和它的闭包
    就通过 scope-chain 捕获这个槽位，自引用的递归在调用时命中的是局部闭包本体。以下情况跳过预绑定：
    类属性目标（隐式 this 存取，包括闭包代码 parentClassCodeIndex=0 这种形状，它经 scope-chain 的 CodeClass
    分支解析）、extern/const/外层作用域符号，以及当前作用域已经先读过这个名字。只有作用域链
    完全没有绑定过这个名字时才预绑定；模块里有同名符号不影响预绑定（按 spec 6.7，局部遮蔽
    模块绑定，闭包读取到的是局部，这正是自引用闭包约定的行为）。
  - 调用路径的 LEGB: 把 scope-chain 分支提到模块 global 分支之前。scope-chain 分支只认真实局部，
    用 localDeclNames 做守卫，与 CompileName 的捕获守卫一致（属性名占位符不能被捕获）。
    链上命中的如果不是真实局部，仍然走原来的
    流程回落到模块查找。
  - 直接读取的守卫: 如果 RHS 在当前作用域直接读目标名（走 AST 查一遍，不进入 AnonFunc 的嵌套
    作用域，属性名和 kw 标签不算读取），就跳过预绑定，保持原来的流程。这样 spec 6.7 规定的
    先读后写编译错误（`g = g + 1` → "creates a local, but an outer was read earlier"）继续有效，
    未定义名在运行期报 NameError 的语义也继续有效。
- **验证**（macOS arm64 release，affa2c65）:
  - 三个变体全部修好：变体 A（没有模块符号）从 NameError 变成递归返回 3 ✓；变体 B（模块里有同名函数）
    原来会静默绑到 MODULE-MK-1，现在输出 local-done ✓；变体 C（定时器重新装载链）里 TimerLoop 不再因为
    没人观察的故障被杀掉，fired=6 的顺序也正确 ✓（4 种调度模式各跑一遍）。
  - 语义保持探针：twolevel 传递捕获 15 ✓；先读后写的编译错误仍然报 ✓；未定义名运行期 NameError ✓；
    test_anonymous_func（含类属性累加器闭包；预绑定的第一次实现曾把它破坏，加上类属性守卫和链守卫后修好）全部通过 ✓。
  - 回归：协程类目 119 个用例 × 4 模式 = 476 次运行，失败 18 次，与既有基线完全一致（没有新增）；`mem_suite` 29/29；
    全量单轮套件主 1057/1057 + SPEC 379/379 + stress 1043/1043 + ut 207/207
    （唯一的 FAIL 是 test_http_timeout：SPEC fixture 的服务端在被中断后又继续跑，所以没有就位；
    把 fixture 放好之后单独重跑 PASS。这不是代码缺陷）。
- **状态**: resolved（2026-09-30 审计方验收通过）

## 审计方验收（2026-09-30，macOS arm64 release，c25c3d10）

- 三个变体独立复验：变体 A 从 NameError 变成递归返回 3；变体 B 模块里有同名符号时输出 local-done，
  不再静默绑错；定时器重新装载链 test_co_timer_closure_stress 全部通过。
- 语义保持：spec 6.7 的先读后写编译错误仍然有效；未定义名运行期 NameError 仍然有效；test_class_barename_* 6 个、
  test_class_this_* 2 个、test_anonymous_func 全部通过。
- 全量套件连跑 3 轮全部通过（编译器这一侧的改动没有回归）。
- **状态: resolved**
