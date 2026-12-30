# Issue #539: [lexer·低中] 字符串内行尾反斜杠被拒绝，且诊断列号 uint64 下溢（18446744073709551614）

- 类别：词法
- 风险：低中（解析失败 + 无意义列号；#379 修复记录声称"行尾反斜杠为内容"与实现不符）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-20 开发方修复完成，待审计方验收；修复记录见 reviews/issues/tofix_issue_539.md）

## 现象（实测，macOS arm64 release）

```al
a = "line1 \
  tail"
```

实测：`[AL1001] ... unexpected string literal (\n): 'line1 \  tail', position: 6, col: 18446744073709551614`（rc=1）——列号 uint64 下溢；且修复记录声称行尾反斜杠是内容，实际拒绝。

## 复现测试用例

`tests/lexer/test_string_line_continuation.al`（守卫已写入仓库，当前 RED：eval 该形状报语法错误）。

## SPEC 引用

§9.1（字符串字面量转义表：`\` + 换行的语义需定论——内容或续行，二选一入 SPEC）。

## 源码证据

`lang/c/lexer/lexer.cc` 字符串扫描的行尾反斜杠分支与列号回退计算（col 减法下溢）。

## 修复方向

定论语义（建议：反斜杠+换行为内容，保持与多行字符串一致性），lexer 分支按定论实现；列号计算钳制非负。
