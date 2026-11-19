# Issue #296 — [vm/semantics·中·open] str 与 number 混合相加静默拼接（SPEC 要求 TypeError）

- **分类**: VM / 运算符语义
- **风险**: **中**（违背类型强制约定——`1 + "s"` 产出 `"1s"` 且退出码 0，
  数字参与字符串拼接的错误（如循环计数器拼进日志、索引运算误拼）静默通过；
  与 SPEC 的强类型算术口径不一致）
- **日期**: 2026-11-19
- **状态**: open（守卫 `tests/type_annot/test_str_concat_error.al` 固定该分歧，
  当前为实现现状的活体复现）

## 现象（实测）

```
x = 1 + "s"    # 期望（按类型强制约定）: TypeError
               # 实际: x == "1s"，退出码 0
```

两个操作数方向均如此：`str + int/float/bool` 与 `int/float + str` 都走
字符串拼接分支，无任何报错。

## 根因方向

`lang/c/vm/vm.cc` 的 `InstBinaryAdd`：`lhs.IsString() || rhs.IsString()`
分支对**两个操作数**都调用 `AppendSlotStr`，字符串分支吞掉了
number+string 组合，未按算术类型强制规则先校验混合类型。

## 期望行为

混合 str/number 的 `+` 抛 `TypeError`，提示操作数不可相加、需显式
`str(x)` / f-string 转换。修复后守卫转绿（当前守卫无断言，实现现状下
静默通过——修复时应改为断言 `1 + "s"` 抛 TypeError）。

## 复现

```bash
printf 'x = 1 + "s"\n<: x\n' > /tmp/mixed_add.al && al /tmp/mixed_add.al
# 实际输出 "1s"；期望 TypeError
```
