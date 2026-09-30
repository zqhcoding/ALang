# tofix_issue_112 — 自引用闭包错误绑定到模块符号（编译器作用域/调用解析）

- **根因**（两层叠加）:
  1. **绑定时序**: CompileAssign 先编译 RHS、后把赋值目标登记为局部——RHS 内（含其创建的闭包内）对目标的
     引用在编译期落入模块符号分类。
  2. **调用解析优先级**: 调用路径（`mk(n-1)` 走 Call 分支而非 CompileName）把模块 global 分支排在
     scope-chain（父函数局部 upvalue）之前——违反 CompileName 读取路径已实现的 LEGB 顺序
     （FindSymbolInScopeChain 自身注释即声明 "parent-function variables shadow module-level globals"）。
- **修复**（ed49509 + affa2c65）:
  - **预绑定**: RHS 编译前将赋值目标登记为当前函数局部（`AddSymbol` + localDeclNames），使 RHS 及其闭包
    经 scope-chain 捕获该槽位（自引用递归在调用时命中局部闭包本体）。守卫：类属性目标（隐式 this 存取，
    含闭包代码 parentClassCodeIndex=0 的形状——经 scope-chain 的 CodeClass 分支解析，跳过预绑定）、
    extern/const/外层作用域符号/当前作用域先读均跳过；**作用域链全未绑定才预绑定**——模块命中不阻止
    （局部按 spec 6.7 遮蔽模块绑定，闭包读取捕获局部，即自引用闭包契约）。
  - **调用路径 LEGB**: scope-chain（真实局部，localDeclNames 守卫对齐 CompileName 的捕获守卫——属性名
    占位符不可捕获）分支提升到模块 global 分支之前；非真实局部的链命中保持旧流程落回模块查找。
  - **直接读守卫**: RHS 在**当前作用域**直接读目标名（AST 走查，不下钻 AnonFunc 嵌套作用域，属性名/
    kw 标签不算读取）→ 跳过预绑定保持旧流程——spec 6.7 的先读后写编译错误
    （`g = g + 1` → "creates a local, but an outer was read earlier"）存活，未定义名运行期
    NameError 语义存活。
- **验证**（macOS arm64 release，affa2c65）:
  - 三变体全修复：A（无模块符号）NameError → 递归返回 3 ✓；B（同名模块函数）MODULE-MK-1 静默错绑 →
    local-done ✓；C（定时器重武装链）TimerLoop 不再被无人观察故障杀死，fired=6 全序正确 ✓（×4 调度模式）。
  - 语义保持探针：twolevel 传递捕获 15 ✓；先读后写编译错误 ✓；未定义名运行期 NameError ✓；
    test_anonymous_func（含类属性累加器闭包，预绑定首次实现曾破坏之，经类属性守卫 + 链守卫修复）全过 ✓。
  - 回归：协程类目 119 × 4 模式 = 476 跑，失败 18 = 精确既有基线（零新增）；`mem_suite` **29/29**；
    全量单轮套件主 **1057/1057** + SPEC **379/379** + stress **1043/1043** + ut **207/207**
    （唯一 FAIL 为 test_http_timeout——SPEC fixture 服务端在斩断续跑竞态中缺位，fixture 就位后
    standalone 复跑 PASS，非代码缺陷）。
- **状态**: resolved（2026-09-30 蓝军验收通过）

## 蓝军验收（2026-09-30，macOS arm64 release，c25c3d10）

- 三变体独立复验：A NameError → 递归返回 3；B 同名模块符号 → local-done（不再静默错绑）；
  定时器重武装链 test_co_timer_closure_stress 全过。
- 语义保持：spec 6.7 先读后写编译错误存活；未定义名运行期 NameError 存活；test_class_barename_* ×6、
  test_class_this_* ×2、test_anonymous_func 全过。
- 全量套件 3 轮全绿（编译器改动面无回归）。
- **状态: resolved**
