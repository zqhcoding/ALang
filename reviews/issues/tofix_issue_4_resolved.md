# Issue 4 — `.len()`（带括号方法调用形式）报误导性错误信息 — 【tofix】

- **问题编号**: 4
- **分类**: 错误信息质量（健壮性）
- **修复状态**: tofix（修复已合入，等待问题单报告者验收与回归测试）
- **修复日期**: 2026-08-18
- **修复提交**: （见本文件底部 commit 记录）

## 复现情况（修复前验证）

`tests/error/test_array_method_len_call.al`：`result.len()` 输出误导性错误
`error: unknown array method 'len'`，但 `len` 作为属性**存在**，只是不支持方法调用形式。

## 修复内容

`lang/c/vm/vm.cc` `HandleArrayMethod()` 兜底分支前新增 `len` / `length` 专门分支：

```cpp
} else if (method == "len" || method == "length") {
  throw RuntimeError("error: '" + method + "' is a property, not a method -- use '." + method +
                     "' without parentheses", ...);
} else {
  throw RuntimeError("error: unknown array method '" + method + "'", ...);
}
```

并同步更新守卫测试 `tests/error/test_array_method_len_call.expected` 期望消息为
`error: 'len' is a property, not a method -- use '.len' without parentheses`。

> 2026-08-19 修正（提交 `9638e4fd`）：错误消息中的 em-dash（`—`）改为 ASCII `--`。
> 原因：Windows 控制台（OEM 代码页）会乱码 UTF-8 的 em-dash，导致 alang 输出与
> `.expected` 不匹配而误报失败。改用 `--` 后守卫测试转正。

## 验证记录（修复后）

| 用例 | 结果 |
|------|------|
| `tests/error/test_array_method_len_call.al`（守卫测试） | exit=1，输出 `error: 'len' is a property, not a method -- use '.len' without parentheses`，与 `.expected` 匹配 |
| `r.doesNotExist()`（真正未知方法） | 仍为 `error: unknown array method 'doesNotExist'`（兜底逻辑不受影响） |
| `.len` 属性访问（`r.len`、`[1,2,3].len`、`{"k":1}.len`） | 正常 |
| 回归：array / list / dict / string категорий | 无新增失败 |

## 待报告者验收

- 请运行 `tests/error/test_array_method_len_call.al` 确认转正（exit=1 + 提示属性写法）；
- 请确认 `.len` 属性形式（SPEC §8.1/§10.3/§9.6）不受影响；
- 请运行完整测试套件回归，确认无新增失败。

## 报告者验收（2026-08-19）

- ✅ `tests/error/test_array_method_len_call.al` exit=1，输出 `error: 'len' is a property, not a method -- use '.len' without parentheses`，与 `.expected`（ASCII `--` 版本）匹配
- ✅ `.len` 属性形式不受影响（SPEC §8.1/§10.3/§9.6）
- ✅ 完整测试套件回归：主套件 408/409、SPEC 298/298、单元测试 46/46
- ✅ 状态更新：open → resolved