# Issue 4 — `.len()`（带括号方法调用形式）报误导性错误信息（低）

- **问题编号**: 4
- **问题分类**: 错误信息质量（健壮性）
- **风险等级**: 低（功能不受影响，`.len` 属性形式正常；仅错误信息有误导性）
- **日期**: 2026-08-17
- **状态**: **resolved**（2026-08-19 蓝军验收通过；见 tofix_issue_4_resolved.md）

## SPEC 中预期行为引用

- `A_LANG_SPECIFICATION.md` §8.1、§10.3、§9.6：`.len` 是**属性访问**（无括号），如 `arr.len`、`d.len`、`s.len`；
- SPEC 中未定义 `.len()`（带括号的方法调用）形式。

结论：`.len()` 不是 SPEC 语法，报错合理。但报错信息质量有改进空间（见下）。

## 实际实现源码证据

`lang/c/vm/vm.cc:2433`（`HandleArrayMethod` 兜底分支）：

```cpp
} else {
  throw RuntimeError("error: unknown array method '" + method + "'", ...);
}
```

`.len` 通过 `attrs.Insert(LenNameId(), lenSlot)` 存为对象属性（vm.cc:2388 等），由 `InstLoadAttr` 快速路径（vm.cc:8345 `attrId == lenNameId_`）读取。`.len()` 走 `InstCallMethod` → `HandleArrayMethod`，因无 `"len"` 方法分支落入兜底。

## 复现测试用例

**回归守卫测试**：`tests/error/test_array_method_len_call.al`（加入 tests/run.sh 套件，当前按预期失败验证错误信息）。

最小复现（临时文件）：

```al
# len_call.al
result = [1, 2, 3]
<: result.len()   # error: unknown array method 'len'
```

实际输出：

```
error: unknown array method 'len'
```

## 危害与现象

- 用户误写 `.len()` 时得到 "unknown array method 'len'"——但 `len` 作为属性**存在**，只是不支持方法调用形式；
- 错误信息未提示正确写法（`.len` 属性），对用户不友好；
- 其余 `.len` 属性访问正常，无功能影响。

## 备注

改进建议：`HandleArrayMethod` 中对 `"len"` 增加专门分支，提示「`.len` is a property, not a method — use `.len` without parentheses」。（低优先级，不影响正确性）