# tofix_issue_155: 基数前缀静默零值

- 修复提交: bdee56de
- 根因: x = 0x 这类空基数前缀回落到十进制，剩余字符又变成裸名语句，rc=0 且没有任何诊断
- 修复: 词法层显式拒绝：空基数前缀（RadixPrefixNoDigits）与数字-标识符粘连（DigitIdentifierGlue）
- 开发方验证: 守卫 test_radix_prefix_silent_zero 转绿；ut/lexer 同步；SPEC §2.1 同步
- 审计方验收（2026-10-10）: 守卫回归 2 轮，六种非法形态的探针全部拒绝，合法形态不受影响（0x1F/1e5/1e-3）；SPEC 核实 0b/0o/1_000 本来就属于非法写法
