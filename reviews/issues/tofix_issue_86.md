# tofix Issue #86: [设计评审] str→int atoi 族宽松解析 + 隐式八进制

- **修复**: 2026-09-24
- **对应 issue**: `issue_86_design_str_int_atoi_lenient_20260923.md`
- **状态**: tofix（待蓝军验收）

## 定案与修复

采用 issue 修订提案的 **方案 (b) 严格化**（对齐 Python/Go 严格解析惯例）。
根因是 `int()` 字符串分支复用 `std::stoll(base=0)`：base-0 语义带来
「`0` 前缀=八进制」「尾部垃圾静默截断」「`0o` 前缀不识别（`"0o17"` 经
stoll 只吃掉 `0` 返 0）」三重陷阱。

修复（`lang/c/vm/vm.cc` int() SlotString 分支）：重写为严格解析——

1. 仅容许首尾空白（与 Python 一致）；
2. 可选正负号；前缀分派 `0x`/`0X`→hex、`0b`/`0B`→binary、
   `0o`/`0O`→octal；其余**一律十进制**（`"0755"`→755、`"08"`→8，
   隐式八进制移除）；
3. 逐数字校验（`"12abc"`、`"0z1"`、`"0x"`、`"0o18"`、`"1.5"` 均抛
   `ValueError`），int64 溢出抛 `ValueError`；
4. 源码字面量路径不受影响（编译器本就在更早的层拒绝前导零字面量，
   §22 字面量规则不变）。

`input()` 自动类型推断的 strtoll 路径保持原状（独立契约，非本单范围）。

## SPEC 同步

- §18.6 类型转换两表 int 行改写为严格解析契约（含 `"0755"`→755 示例）。
- §18.6 用例 `int("017")` 注释从 `15 (octal)` 改为 `17 (十进制)`。
- §22 字面量校验注记的「int() 遵循 base 自适应（含八进制）」改为严格
  解析描述。

## 守卫同步（tofix 流程内）

- `tests/builtin/test_str_to_int_lenient_parse.al` 由现状钉改写为
  GREEN：755/15/31/5/8/42 空白容忍 + 两类 ValueError。
- `tests/SPEC/18_other/6_builtin_functions/test_int_hex_oct_spec.al`
  按新契约重写（原为「impl-defined 宽容断言」形状：`511||0` 等）。
- `tests/error/test_literal_leading_zero.al` 注释中 int("017") 语义
  描述同步。
- 既有三份 int() 断言同步（017→17、08/09→8/9、12abc→ValueError）：
  tests/builtin/test_conversion_error_paths.al（消息断言改前缀匹配 +
  017 行）、test_builtin_edge_cases.al（Test 2/3/4）、
  test_builtin_convert_battery.al（017 行 + 12abc 行 + 08/09 行）。

## 关联说明

- 阶段 6 歧义 A2（int()/float() 宽松前缀解析）当时「钉定现状」且明文
  「部分解析是否算失败未定义」——本单定案即对该未定义域收口；A2 的
  float() 侧（"1.5x"→1.5）本单未动，int 严格 / float 宽松的不对称
  留待所有者定夺（建议后续对齐）。

## 验证记录（红方）

- 上述三测试全绿；手工 16 形态探针（含 `"-0xFF"`→-255、
  `"99999999999999999999999"`→ValueError）全部符合预期。
