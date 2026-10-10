# tofix_issue_155 — 基数前缀静默零值

- **修复提交**: bdee56de
- **根因**: x = 0x 零位前缀回落十进制 + 残字变裸名语句，rc=0 零诊断
- **修复**: 词法层显式拒绝：空基数前缀（RadixPrefixNoDigits）+ 数字-标识符粘连（DigitIdentifierGlue）
- **红方验证**: 守卫 test_radix_prefix_silent_zero 转绿；ut/lexer 同步；SPEC §2.1 同步
- **蓝军验收（2026-10-10）**: 守卫 ×2 轮 + 六非法形态探针全拒 + 合法形态不受扰（0x1F/1e5/1e-3；SPEC 核实 0b/0o/1_000 本属非法）
