# issue_592: filter 谓词返回容器或类实例时被当作真，与条件真值表不一致

- **类别**: 内置方法 / 容器（lang/c/vm/core/builtin 的 list_methods.cc、dict_methods.cc、set_methods.cc；lang/c/vm/core/ops/call.cc 的 IsTruthy）
- **风险**: 低中（SPEC 对谓词结果的真值规则没有写明；需要先定论）
- **日期**: 2026-12-30
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）

## 现象（macOS arm64，release 构建，树 8bbf8df53）

```al
println([1, 2].filter(function(x) { return [] }))
if [] {
    println("x")
}
```

第一行输出 `[1, 2]`：谓词返回空列表被当作真。第二行抛出
`TypeError: the condition type is not usable as boolean: '[]'`。谓词返回类实例时 filter 同样保留全部元素。

## 根因

filter 的三个实现以 `IsTruthy`（`lang/c/vm/core/ops/call.cc:735` 起）判定谓词结果，该函数对容器与类实例返回真。
条件语句使用 `SlotConditionTruth`（`lang/c/vm/core/ops/control.cc:51`），对这两类值抛出 TypeError。SPEC_zh.md §4.5.3 写明容器既不能作为条件，也不能作为 `not` 的操作数；
§9.7.20、§11.5.15、§12.3.13 对 filter 只写谓词为真的元素被保留，没有定义容器结果的真值。

## 影响与 SPEC 归属

同一个值在 `if` 中是类型错误，在 filter 中是真。先在 SPEC 中定论 filter 谓词结果沿用条件真值表，或写明 filter
按 `IsTruthy` 的规则判定；两种定论都需要中英文同步。

## 复现测试用例

`tests/list/test_container_filter_truth_parity.al`（当前状态：预期失败，rc=1；守卫按"与条件真值表一致"书写，SPEC
定论相反时改写守卫）。

## 复现命令

```
cd <checkout>
output/bin/al tests/list/test_container_filter_truth_parity.al
```

## 修复方向

SPEC 中英文补写 filter 谓词结果的真值规则；若与条件一致，三个 filter 实现改用 `SlotConditionTruth`。

## 验收标准

1. SPEC 定论写入中英文。
2. 守卫与 SPEC 定论一致并通过。
