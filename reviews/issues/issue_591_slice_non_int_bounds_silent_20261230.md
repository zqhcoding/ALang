# issue_591: str.slice 与下标切片对非整数边界静默按缺省处理

- **类别**: 内置方法 / 切片（lang/c/vm/core/builtin/string_methods.cc 的 slice 分支；lang/c/vm/core/ops/attr.cc 的 InstLoadSlice）
- **风险**: 中（传错类型的边界值不报错，返回整段数据；是 #403 修复遗漏的同族站点）
- **日期**: 2026-12-30
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）

## 现象（macOS arm64，release 构建，树 8bbf8df53）

| 表达式 | 实际结果 | 预期 |
|---|---|---|
| `"hello world".slice("1", "4")` | `hello world` | TypeError |
| `"hello world".slice(0, 5, 2.0)` | `hello` | TypeError |
| `a = [1,2,3,4,5]`，`a["1":"4"]` | `[1, 2, 3, 4, 5]` | TypeError |
| `a[1.0:4.0]` | `[1, 2, 3, 4, 5]` | TypeError |
| `a[1:4:2.0]` | `[2, 3, 4]` | TypeError |

`list.slice` 对同样的输入抛出 TypeError（#403 已修）。

## 根因

`string_methods.cc` 的 `slice` 分支（第 456-496 行）与 `attr.cc` 的 `InstLoadSlice`（第 2022 行起，列表臂与 bytes 臂）
对非整数槽按"未提供"处理。SPEC 9.7.16 与 §10.7 写明字符串与列表的切片方法、下标切片共用同一契约。

## 影响

边界值类型错误时返回整段数据，错误被隐藏。列表方法、字符串方法、下标语法三种入口的行为不一致。

## 复现测试用例

`tests/string/test_string_slice_non_int_reject.al`（当前状态：预期失败，rc=1，首个断言
"str.slice accepted string bounds"）。

## 复现命令

```
cd <checkout>
output/bin/al tests/string/test_string_slice_non_int_reject.al
```

## 修复方向

三个入口的边界值校验改为与 `list.slice` 相同的严格整数检查，非整数抛出 TypeError；字节串切片一并核对。

## 验收标准

1. 守卫通过。
2. `tests/string`、`tests/list`、`tests/array` 聚焦套件通过。
3. JIT 开启与 `-j=disable` 下守卫结果一致。
