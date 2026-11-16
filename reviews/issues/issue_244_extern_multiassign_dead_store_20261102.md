# Issue #244 — [compiler/作用域] extern + 多重赋值目标为死存储（外层绑定不更新）

- **类目**：compiler / 作用域（extern 语义）
- **风险**：高（静默丢失写入 + 未赋值外层名 NameError，无诊断）
- **日期**：2026-11-02
- **状态**: resolved（2026-11-03 蓝军验收通过：test_extern_multiassign_store.al 直跑绿 + 双轮套件绿；状态行 2026-11-16 审计对齐）

## 现象（实测）

```al
a = 0
function M() {
  extern a
  a, b = [1, 2]
  return a        # 返回 0，全局 a 仍为 0 —— 写入丢失
}

pa = 1
pb = 2
function Outer() {
  function Inner() {
    extern pa, pb
    pa, pb = [10, 20]
    return [pa, pb]   # 返回 [1, 2]（外层旧值），外层未变
  }
}

function F() {
  extern q
  q, r = [7, 8]
  return q        # NameError: undefined module symbol 'q'
}
```

单变量 `extern a; a = v` 正常写入外层；`for-in` 的 extern 元素写入也正常
（对照项）。仅多重赋值目标的 Name 路径失效。

## 根因方向

`lang/c/compiler/stmt_assign.cc` `CompileMultiAssign`（`:610` 起）：
target-Name 路径（`:674-747`）直接按找到的符号索引发 `Inst_StoreLocal`/
`Inst_StoreName`，未走 `CompileAssign` 的 extern/upvalue/global 路由；
"先读后写"守卫（`OuterNameWasRead`，`:671`）也只挂在新符号路径上。

## 修复方向

MultiAssign 的 Name 目标复用 `CompileAssign` 的解析（extern → StoreUpvalue/
StoreGlobal），并补齐先读后写检查；补 extern×多重赋值回归用例。
