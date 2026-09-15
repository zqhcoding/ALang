# Issue #55: NUL 开头的非空字符串在条件判断中为 falsy（strlen 真值判断）

- **日期**: 2026-09-13
- **状态**: resolved（2026-09-15 蓝军验收通过；见 `tofix_issue_55_resolved.md`）
- **严重度**: 低
- **类别**: VM 正确性（条件真值 × NUL 字符串）
- **发现途径**: 阶段 5 作用域/函数/控制流专项，实现审计假设 P0-7

## 现象

条件真值判断对 str 使用 strlen，在首个 NUL 字节处截断——「NUL 开头的非空字符串」
被当作 falsy：

```
t = "\x00"       # len == 1，t != "" 成立
if t { } else { }   # 实测走 else（falsy）——非空串应为 truthy

u = "\x00ab"     # len == 3
if u { } else { }   # 实测走 else（falsy）

s = "a\x00b"     # 首字节非 NUL → truthy（strlen 恰好看到 "a"）
```

真值结果取决于 NUL 的位置，属静默的值相关分支错误。

## 根因

- `lang/c/vm/vm.cc:10788` / `:10851` 两处真值判断（JumpTrue/JumpFalse 家族）：str
  分支按 `c_str()` strlen 判空。
- 对照：#12（8916536）已把字符串**长度**全链路改为携带 `strLen`（含 NUL）、比较
  全字节化；真值判断是遗漏站点。

## SPEC 引用

- §4.5 真值/条件语义（非空字符串为真）；§9.3 `\xNN` 转义与 NUL 字节合法（§16.1.4
  补文档）；§27.5 字符串比较按字节。含 NUL 的合法字符串在条件中按「空串」处理
  与上述均不一致。

## 复现测试用例

- `tests/control_flow/test_nul_string_truthiness.al`（当前 FAIL：单 NUL 与 NUL 开头
  字符串断言 truthy 触发）

## 风险等级与危害

低。触发面窄（需要字符串数据以 NUL 开头，如二进制协议帧），但一旦触发是静默
逻辑反转。修复面小：真值判断改用已贯通的 `strLen`。

## 修复方案建议（蓝军仅建议，不合入）

str 真值判断改读 Slot 携带的 `strLen`（#12 已建立），与 `SlotEqual` 的字节化语义
对齐；顺带核对 `&&`/`||` 短路常量路径（vm.cc 同族函数）无相同站点遗漏。
