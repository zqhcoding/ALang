# 514 — [编译器/高] 方法调用接收者捕获被同名模块绑定遮蔽：闭包读到模块绑定而非外围函数局部

- **类别**: 编译器（方法调用接收者解析的层级顺序）
- **风险**: 高（外围函数局部被同名模块绑定遮蔽，闭包内方法调用抛 TypeError 或读到错误值；
  gc 套件的 weakref callable 守卫被上游 db58bbc3c 引入此回归后必挂）
- **日期**: 2026-12-18
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_514_resolved.md`）。原状态记录：tofix（2026-12-18 开发方修复，待审计方验收）

## 实测行为（macOS arm64，bisect 已定位）

上游 db58bbc3c（capture re-bound loop bindings by slot）之后，`tests/gc/test_gc_weakref_callable.al`
场景 3 必挂：`wa.get()(n - 1)` 在闭包 A 内报 `TypeError: expected callable slot, got: void`——
A 捕获的是 MakeMutual 的局部 `wa`（先赋 void、闭包创建后再重绑 weakref），但读到的是**模块级
同名绑定**（场景 1 遗留的 void）。bisect：a13138a56 通过，db58bbc3c 必挂；与本会话全部提交无关
（它们不触碰编译器）。

最小复现（模块级同名绑定是必要条件——改名为 zz 即通过）：

```al
wa = void                      # 模块级 wa
function MakeMutual() {
    wa = void                  # 函数局部 wa（遮蔽模块绑定）
    function A(n) {
        if n <= 0 { return "end" }
        return wa.get()(n - 1) # A 的接收者编译成 LoadGlobal(wa)——bug
    }
    wa = weakref(A)
    return A
}
f = MakeMutual()
f(2)                           # db58bbc3c: TypeError（读到模块 wa=void）
```

字节码对照：无同名模块绑定时 A 的接收者是 `LoadUpvalue (wa)`（正确）；有同名模块绑定时变成
`LoadGlobal (wa)`（错误）。

## 根因

db58bbc3c 给方法调用接收者捕获加了"作用域链命中即按槽位捕获"的判定
（`receiverChainCapturesSlot`，要求 `localDeclNames` 确认），并以它关闭前向捕获路径（按名
记录正是它要修的缺陷）。但接收者的**模块层查找没有被同样的条件关闭**：`FindGlobalSymbolIndex`
先于 objIndex==-1 的作用域链分支执行，同名模块绑定存在时 objIndex 命中，链分支被整体跳过，
接收者按 LoadGlobal 发射——"父局部遮蔽同名模块绑定"（CompileName 读路径与 Python LEGB 的
既有序）在接收者路径上被破坏。db58bbc3c 之前该形状靠前向捕获路径先命中（fwdCapturedEntity
关掉模块层查找）而幸存；db58bbc3c 对链已映射的名字关闭前向路径后，这层保护就没了。

## 修复

接收者解析计算 `receiverChainMappedLocal`（链在外围非类作用域映射了该名字）并把它同时用于
两处：关闭前向捕获路径（原 receiverChainCapturesSlot 的职责，localDeclNames 精化保留）与
**关闭模块层查找**。链命中后由既有链分支发射：真局部按槽位捕获 upvalue（db58bbc3c 的目标
行为），非真局部走原有 deferred 路径；模块绑定只能在外围作用域都没有该名字时兜底。

## 守卫

- `tests/gc/test_gc_weakref_callable.al`（既有，db58bbc3c 后必挂，修复后通过）。
- 上游 db58bbc3c 的两个守卫（test_rebound_loop_binding_capture_void /
  test_forward_capture_rebound_loop_binding）修复后仍通过——按槽位捕获的目标行为保持。
- functions/gc/class/coroutine 聚焦套件 418/418 × 3 轮 + 并行轮 187/187（macOS，含 SPEC
  455/455）。

## 复现命令

```
output/bin/al tests/gc/test_gc_weakref_callable.al
# db58bbc3c: 场景 3 报 TypeError: expected callable slot, got: void，退出码 1
```
