# Issue #523: [compiler·高] 嵌套捕获环拒绝误伤两个合法形状（幽灵环；#487 修复的过拒面）

- 类别：编译器正确性
- 风险：高（合法且无泄漏的程序被拒绝编译；移植代码成批命中）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-22 开发方修复完成，待审计方验收。形状 B 改为可编译可运行：读取外层函数自己的名字绑定正在运行的闭包，不构成捕获环；形状 A 维持拒绝并按 SPEC §6.5 更正守卫断言。修复记录见 reviews/issues/tofix_issue_523.md）

## 现象（实测，两个形状均 AL2001 拒绝，改名对照组编译通过且运行正确）

形状 A——同名遮蔽家族：后代闭包捕获祖父作用域函数，中间作用域在其后定义同名遮蔽函数：

```al
function Outer() {
    function N() { return 1 }
    function Q() {
        function Helper() { return N }
        function N() { return Helper }
        return [Helper, N]
    }
    return Q
}
```

实测：`[AL2001] nested function closures capture each other (Helper -> N -> Helper)`。把内层 `function N` 改名为 `N2` 后编译通过、运行输出 `list`——两个程序的运行时捕获图完全相同，证明拒绝只取决于命名而非真实捕获结构。

形状 B——隔层同名自读：后代捕获祖父层同名函数（真实捕获图仅一条边）：

```al
function Make() {
    function F() {
        function Inner() { return F }
        return Inner
    }
    return F
}
```

实测：`[AL2001] nested function closures capture each other (F -> F)`——`F` 自身没有任何捕获边，环文本与真实泄漏点不符。该形状的环来自转递上值设计（F 的闭包被迫绑定 Make 的 F 槽位上值，槽里存着 F 自己的闭包），拒绝本身有泄漏依据，但报错文本与 SPEC §6.5 描述的"两个函数互相捕获"形状不符，且该家族未入 SPEC。

## 复现测试用例

`tests/error/test_capture_ring_acceptance.al`（守卫已写入仓库，当前 RED：守卫文件自身被 AL2001 编译拒绝）。

## SPEC 引用

§6.5（嵌套函数捕获环的三类记载：两函数互引、更深链闭合、extern 自读写——同名遮蔽家族与隔层同名家族均未记载）。

## 源码证据

`lang/c/compiler/symbols.cc:543-552`（resolve lambda 按"检查时刻"的 nestedFuncDefs 链解析名字）、`:568-576`（按 resolve 建边）、`:580-601`（DFS 报环）；`:240-315`（PropagateFreeVar 转递登记把后代捕获的名字记入中间层 freeVarNames，resolve 为其建边包括假自环）。

## 影响

同名遮蔽是 JS/Python/Lua 的常规写法；移植代码会成批命中拒绝。

## 修复方向

resolve 按捕获语句编译时刻的名字解析结果建边（记录每次捕获的实际目标定义），而非检查时刻重解析；转递登记区分"本层真实捕获"与"为后代转递"两类，后者不参与本层环检测。形状 B 若保留拒绝，SPEC §6.5 补段并把环文本改为真实边链。
