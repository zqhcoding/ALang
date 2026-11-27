# Issue 4: `.len()`（带括号方法调用形式）报误导性错误信息（低）

- **问题编号**: 4
- **问题分类**: 错误信息质量（健壮性）
- **风险等级**: 低（功能不受影响，`.len` 属性形式正常；仅错误信息有误导性）
- **日期**: 2026-08-17
- **状态**: resolved（2026-08-19 审计方验收通过；见 tofix_issue_4_resolved.md）

## SPEC 中预期行为引用

- `A_LANG_SPECIFICATION.md` §8.1、§10.3、§9.6：`.len` 是属性访问，不带括号，如 `arr.len`、`d.len`、`s.len`；
- SPEC 里没有定义 `.len()` 这种带括号的方法调用形式。

结论：`.len()` 不是 SPEC 语法，报错本身合理，但错误信息的表述还可以改进（见下）。

## 实际实现源码证据

`lang/c/vm/vm.cc:2433`（`HandleArrayMethod` 的默认分支）：

```cpp
} else {
  throw RuntimeError("error: unknown array method '" + method + "'", ...);
}
```

`.len` 是用 `attrs.Insert(LenNameId(), lenSlot)` 存进对象的属性（vm.cc:2388 等），读取走 `InstLoadAttr` 的快速路径（vm.cc:8345 判断 `attrId == lenNameId_`）。写成 `.len()` 时走 `InstCallMethod`，进到 `HandleArrayMethod`；那里没有 `"len"` 的方法分支，于是落到默认分支。

## 复现测试用例

回归守卫测试：`tests/error/test_array_method_len_call.al`（加入 tests/run.sh 套件，当前按预期失败校验错误信息）。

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

- 用户误写 `.len()` 时得到 "unknown array method 'len'"。可是 `len` 作为属性是存在的，只是不支持方法调用这种写法；
- 错误信息没有提示正确写法（`.len` 属性），对用户没有帮助；
- 其余的 `.len` 属性访问都正常，功能没有受影响。

## 备注

改进建议：`HandleArrayMethod` 里为 `"len"` 增加一个专门分支，提示「`.len` is a property, not a method — use `.len` without parentheses」。（优先级低，不影响正确性）