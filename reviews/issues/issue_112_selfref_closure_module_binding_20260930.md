# Issue #112 — [编译器/高] 自引用闭包（`name = function(){ ...uses name... }`）错误绑定到模块符号

- **分类**: 编译器作用域（赋值目标绑定时序 × 闭包自由变量分类 × 调用点解析优先级）
- **风险**: **高**（同名模块符号存在时**静默调用错误函数**——无任何诊断；不存在时运行期 NameError。
  递归闭包是常见写法，命中即行为错误）
- **日期**: 2026-09-30
- **状态**: open（协程全流程审计中发现；与协程无关的通用编译器缺陷，但症状与旧 #111 下游报告的
  "undefined module symbol / 行号错位" 同形）
- **发现途径**: #111（旧）审计中的定时器重武装闭包电池（`mk = function(k){ return function(){ ... After(5, mk(k + 1)) ... } }`）。

## 最小复现（三个变体，全部确定性）

**变体 A — 运行期 NameError**（无同名模块符号）：

```al
function test() {
    mk = function(n) {
        if n <= 0 { return 0 }
        return 1 + mk(n - 1)
    }
    return mk(3)
}
print(test())
```

编译**通过**（`-c` 出字节码）；运行期报 `NameError: undefined module symbol 'mk'`（指向 `mk(n - 1)` 调用点）。

**变体 B — 静默错误绑定**（存在同名模块符号，最危险）：

```al
mk = function(n) {
    return "MODULE-MK-" + str(n)
}
function test() {
    mk = function(n) {
        if n <= 0 { return "local-done" }
        return mk(n - 1)
    }
    return mk(2)
}
print(test())
```

实测输出 `MODULE-MK-1`——局部自引用闭包的递归调用**静默解析到模块级 `mk`**，无任何错误或警告，
局部闭包从未被递归进入。

**变体 C — 定时器协程上下文**（审计电池原始形状，展示连锁后果）：

```al
function ArmRepeated(count) {
    me = this; seq = []
    mk = function(k) {
        return function() {
            me.fired = me.fired + 1
            seq.append("f" + str(k))
            if k < count { After(5, mk(k + 1)) }   # ← 此处 mk 解析失败
        }
    }
    After(5, mk(1))
}
```

首次触发后重武装调用抛 `NameError: undefined module symbol 'mk'`；该故障在 TimerLoop 协程内
**无人观察** → TimerLoop 静默死亡 → 后续所有定时器永不触发（下游"定时器回调链整体停摆"的形状）。
错误行号同时错位（`ln52` 指向非抛出点），与下游报告的"行号错位"一致。

## 根因方向（红队排查记录，供修复参考）

1. `CompileAssign` **先编译 RHS、后绑定赋值目标**：RHS 及其创建的闭包编译时，目标名尚不是当前函数
   作用域的局部，自由变量分类落入模块符号（LoadGlobal）。
2. 调用点解析（`mk(n-1)` 走 Call 路径而非 CompileName）的分支顺序：known-global（含 CallDirect）
   先于 scope-chain upvalue 路径——存在同名模块符号时全局命中即静默错绑（变体 B）；未命中时
   LoadGlobal 运行期失败（变体 A）。
3. 红队已验证的修复方向：**RHS 编译前预绑定赋值目标为局部**（守卫条件：非 extern / 非 const /
   非外层作用域符号 / 当前作用域无先读 / 函数作用域）。实验中预绑定已执行但调用点仍发 LoadGlobal——
   `FindSymbolInScopeChain` 从调用点查预绑定符号未命中（`AddSymbol` 与 `symbolIndexMap` 的同步时机
   待查），需继续排查调用路径的 scope-chain 查询。
4. 语义对齐：Python 风格函数级作用域（§6.7"按 Python 风格的作用域规则"）下，自引用目标应为
   函数级局部，闭包（含 RHS 内创建的）应经 upvalue 捕获该槽位。

## 影响面

- 所有 `name = function(){ ...uses name... }` 形状（递归闭包、自引用状态机、重入式回调重武装）。
- 变体 B 的静默错绑可在无诊断的情况下调用错误函数——数据正确性风险高于崩溃。

## 复现用例（红队已验证上述三个变体，落盘待随修复提交）

独立最小例见本单内联代码；定时器上下文形状见审计电池
（`ArmRepeated` 重武装段，随修复一并落盘为守卫）。
