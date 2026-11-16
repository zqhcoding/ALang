# Issue #242 — [graph/崩溃] 嵌套图调用 SIGSEGV

- **类目**：graph（RUN_TENSOR）/ 崩溃
- **风险**：高（SPEC §18.8.4 描述的用法直接崩溃进程）
- **日期**：2026-11-02
- **状态**: resolved（2026-11-03 蓝军验收通过：test_graph_nested_reject.al 直跑绿 + 双轮套件绿；状态行 2026-11-16 审计对齐）

## 现象（实测）

图定义嵌套图并在外层图中调用内层图，两种形态均 SIGSEGV（exit 139）：

1. 图体内嵌 `graph inner(y) {...}` 定义并调用；
2. 顶层分别定义 `graph inner` / `graph outer`，`outer` 体内调用 `inner(x)`。

非嵌套图（纯 `ops.*` 节点、标量参数的简单图 `graph simple_net(x){ return x*2 }`）工作正常。

## 复现命令

```bash
al --code 'graph inner(y) { return y * 2 }
graph outer(x) { return inner(x) }
print(outer(5))'   # SIGSEGV, exit 139
```

## 影响

SPEC §18.8.4 描述的嵌套图形态不可用（SPEC 已同步标注"未支持"并给出
顶层提升的替代写法）；图组合这一核心用法缺失。

## 根因方向

`lang/rt/runtime/executor.cc` `GraphExecutor::RunGraph` 线程代理 lambda
内解引用空指针（故障地址小偏移，`0x4d`），疑似嵌套图上下文未初始化
即被线程代理捕获使用。

## 修复方向

嵌套图解析期先给出指导性编译错误（快速止血），再评估图上下文传递的
完整实现；修复后补 `tests/` 内 RED→GREEN 守卫。
