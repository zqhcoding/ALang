# tofix_issue_539 — 字符串行尾反斜杠被拒 + 诊断列号 uint64 下溢

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-20 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_539_string_continuation_col_underflow_20261219.md`

## 根因

两层：字符串扫描循环已按"行尾反斜杠是内容"处理（`lexer.cc` 扫描注释明言），但转义
处理器 `UnescapeLiteral` 对 `\` 后跟 `\n` 的形态走 default 分支拒绝——两层口径分裂。
列号下溢在 `escError` 的列回退算式：`column_ - (剩余内容) - 1` 在 size_t 上无钳制，
回退越过 0 即回绕成 18446... 规模的垃圾列号。

## 修复（`lang/c/lexer/lexer.cc`）

1. **内容语义对齐**：转义处理器对 `\` + `\n`/`\r` 原样保留两个字符（反斜杠与换行都
   是内容），与扫描循环口径一致——采用"内容"语义（与守卫常量 14 一致，也与多行
   字符串契约一致）。
2. **列号钳制**：`escError` 的列回退钳到 1，size_t 回绕不再产生垃圾列号。

## 守卫

`tests/lexer/test_string_line_continuation.al`（审计方守卫，未改动）：continuation
形态解析为内容（len=14）+ 普通多行字符串负控，转绿。

## 规范

`SPEC_zh.md` 与 `SPEC_en.md` §10.5 多行字符串补条：行尾反斜杠是内容，反斜杠与其后
换行都原样保留；转义表只覆盖反斜杠后跟转义字符的形态。

## 验证记录（macOS arm64，release 构建，2026-12-20）

- 守卫修复前 RED（`unexpected string literal` + 垃圾列号）、修复后 PASS。
- lexer、string、parser、basic 类目聚焦套件 `--fresh` 六轮全绿（既有转义/多行/
  负控用例零回归——`\n`/`\t`/`\\`/`\xNN` 等转义表形态不受影响）。

## 平台维度（2026-12-20，Windows 实机轮）

Windows 主机（MSVC x64，bundle b3）守卫直跑：`test_string_line_continuation.al` PASS。

## 审计方验收记录（2026-12-30）

守卫 `tests/lexer/test_string_line_continuation.al` 直跑通过。
