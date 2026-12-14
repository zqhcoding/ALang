#265 — [parser/中] dict 字面量键值冒号后换行导致解析状态错乱，报出远离现场的误导性 token 错误

- **类别**: 语法解析健壮性（dict 字面量 × 换行布局敏感性）
- **风险**: 中（合法布局被拒，且报错指向无关 token。多行 dict 是常规写法，
  误导性的报错会把排错带偏；逗号后换行正常，冒号后换行就会触发）
- **日期**: 2026-11-05
- **状态**: resolved（2026-11-07 审计方验收通过：守卫 test_dict_newline_after_colon.al 转正（parser 聚焦 79/79 ×3）；bracketDepth_ 布局直返修复复核无回归）


## 观测行为（实测）

`{"k":` 后直接换行再写值（括号内换行在 ALang 中本应是纯布局）：

```
d1 = {"k":
    "v"}
```

编译器报：

```
can not handle token: [Separator: }]
```

错误指向 dict 收尾的 `}`，而非冒号后的换行现场；解析状态在冒号后已被
破坏，直到下一个与当前表达式不兼容的 token 才暴露。

对照情况（均实测正常）：

- 逗号后换行：`{"a": 1,\n    "b": 2}` 解析通过；
- 值为嵌套 dict 时冒号后换行同样触发（`{"outer": {"uri":\n "x"}}`）；
- 列表字面量 `[` 后换行解析通过。换行不影响布局这一点，只在 `{}` 内冒号后的位置失效。

## 根因（已定位，审查修正）

工单初判「词法器把 `{}` 内换行按语句分隔符处理 / 解析器恢复路径走错」不成立。
真因在词法器缩进机制：`IsIndentBlockStart()`（token.h）把行尾 `:` 一律识别为
Python 风格缩进块的起始（为 `function f():` 换行体设计，`supportIndent_` 常开），
字典键值冒号被误捕获——冒号后换行进入缩进栈，后续 dedent 在语句层注入
`}[PHONY]` 伪 token，解析器在 dict 值位置读到它之后状态错乱，直到收尾 `}`
才报出误导性错误。`[]`/`()` 与逗号后换行不经过缩进块判定，所以正常。

修复：Lexer 增设 `bracketDepth_`（Tokens() 发射点对括号开合计数，排除
`}[PHONY]`；注释/字符串/插值花括号天然不计入），`HandleNewLineIndent()`
  在 `bracketDepth_ > 0` 时按纯布局直接返回：括号未闭合前不做缩进出栈、不注入
伪 token。与 SPEC §4.11.7「括号内换行为纯布局」一致（该条款已同步补入双语文档）。

## 复现命令

```
output/bin/al tests/parser/test_dict_newline_after_colon.al
# 修复前：rc=1，"can not handle token: [Separator: }]"
# 修复后：rc=0，"PASS: parser dict newline after colon"（.expected 已删除转正）
```
