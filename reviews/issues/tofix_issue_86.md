# tofix Issue #86: [设计评审] str→int atoi 族宽松解析 + 隐式八进制

- **修复**: 2026-09-24（int() 严格化）；2026-09-27 增补 **float() 同步严格化**（Owner 定案）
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

## float() 同步严格化（2026-09-27 Owner 定案）

`float()` 字符串分支原用 `std::stod`（同样前缀截断：`"1.5x"`→1.5、
`"1e"`→1）。重写为与 int() 对齐的单字面量严格解析：十进制/科学计数
（`.5`/`5.`/`1e10` 合法，至少一位数字），`inf`/`infinity`/`nan`
（大小写不敏感，Python 兼容）保留，首尾空白容忍；尾部垃圾、残缺
形态（`"1e"`、`"+"`、`""`）抛 `ValueError`。

## SPEC 同步

- §18.6 类型转换两表 int 行改写为严格解析契约（含 `"0755"`→755 示例）。
- §18.6 用例 `int("017")` 注释从 `15 (octal)` 改为 `17 (十进制)`。
- §22 字面量校验注记的「int() 遵循 base 自适应（含八进制）」改为严格
  解析描述。
- §18.6 两表 float 行同步严格契约。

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
  test_builtin_convert_battery.al（017 行 + 12abc 行 + 08/09 行 +
  float("1.5x") 行改 ValueError 断言）。

## 关联说明

- 阶段 6 歧义 A2（int()/float() 宽松前缀解析）当时「钉定现状」且明文
  「部分解析是否算失败未定义」——本单定案即对该未定义域收口（int 与
  float 双侧对齐，A2 关闭）。
