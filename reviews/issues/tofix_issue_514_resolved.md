# tofix_issue_514 — 方法调用接收者解析恢复"外围局部遮蔽同名模块绑定"的层级序

- **状态**: tofix（2026-12-18 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_514_compiler_receiver_shadowed_by_module_binding_20261218.md`

## 根因

db58bbc3c 把方法调用接收者的捕获改为"作用域链命中即按槽位"，并以此关闭前向捕获路径；但接收者
的模块层查找（FindGlobalSymbolIndex）没有被同一条件关闭——同名模块绑定存在时 objIndex 命中，
objIndex==-1 的作用域链分支被整体跳过，接收者按 LoadGlobal 发射，闭包读到模块绑定而非外围
函数局部（bisect：a13138a56 通过、db58bbc3c 必挂；gc 套件 weakref callable 守卫是直接受害面）。

## 修复

`lang/c/compiler/expr_call.cc` 接收者解析：新增 `receiverChainMappedLocal`（链在外围非类作用域
映射了该名字），同时用于关闭前向捕获路径（localDeclNames 精化保留为 receiverChainCapturesSlot）
与关闭模块层查找。链命中后由既有链分支发射真局部的按槽位 upvalue 捕获（db58bbc3c 的目标行为），
非真局部走原有 deferred 路径；模块绑定只在任何外围作用域都没有该名字时兜底。

## 验证记录（macOS arm64，release 构建，2026-12-18）

- `tests/gc/test_gc_weakref_callable.al`：db58bbc3c 必挂（场景 3 TypeError），修复后通过。
- db58bbc3c 的两个守卫（rebound/forward capture）修复后仍通过。
- 最小复现族（模块同名绑定 + 闭包捕获 + 后置重绑的 4 个形状）全部恢复正确读取。
- functions/gc/class/coroutine 聚焦套件 418/418 × 3 轮 + 并行轮 187/187，SPEC 455/455。
