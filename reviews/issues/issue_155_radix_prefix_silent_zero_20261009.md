# Issue #155 — [lexer/编译器/中高] `x = 0x` 静默赋 0：零位基数前缀回落十进制 + 残字变裸名语句

- **分类**: 词法/编译器静默误收（畸形字面量 × 语句隐式分割合力）
- **风险**: **中-高**（无警告无错误地改变程序语义：`0x` 变 0、后续字符变成独立语句；
  fuzzer 高频命中形态，同族 `0b`/`0o`/`1e`/`123abc` 全部静默）
- **日期**: 2026-10-09
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫 ×2 轮 + 六非法形态探针全拒 + 合法形态不受扰；SPEC §2.1 核实 0b/0o/1_000 本属非法））；原记录：词法层显式拒绝：空基数前缀 + 数字-标识符粘连

## 修复记录

两处词法修复（lang/c/lexer/literal.cc，复用 issue #13 尾点浮点的 `TokenType_InvalidString` 带位错误通道）：

- **空基数前缀**：`MatchHex` 对 `0x`/`0X` 后零位数字不再返回 0 回落 `MatchDecimal`，而是记录 `RadixPrefixNoDigits` → `invalid numeric literal '0x': expected hexadecimal digits after the prefix`。
- **数字-标识符粘连**：`MatchDecimal` 在数字跨度后紧跟标识符字符（`123abc`、`0b1010`、`0o17`、`1e`、`1e+`、`1excel`）或失败指数尾部时记录 `DigitIdentifierGlue`；`FindLiteral` 对十六进制尾部粘连（`0x1G`、`0xFF_`）同样拒绝 → `invalid numeric literal '<span>'`。`pos > 0` 守卫保证标识符开头的 token（`x18`）不受影响。

验证：全部缺陷形态（`0x`/`0X`/`0b3`/`0o17`/`123abc`/`1e`/`1e+`/`1excel`/`0x1G`/`0xg`/`0xFF_`）带位报错 rc=1；合法形态（`0x1F`/`0Xff`/`0xDEADBEEF`/`1e18`/`1.5e-3`/`0.5`/`0e5`/`42`/`0`）全部照常解析。`tests/fuzz/test_radix_prefix_silent_zero` 由 RED 转 GREEN；`--only fuzz,lexer,parser,error,error_lineno` 中 lexer/parser/error 全绿（fuzz 剩余 4 FAIL 为 #156-#160 未修 RED 守卫）。SPEC §2.1 字面量校验段已补记两条新编译错误规则。

## 现象

```al
x = 0x
print(x)     # 输出 0 —— 期望：语法错误
```

rc=0、零诊断。同族形态实测全部静默通过（fuzzer 语料逐项验证）：

| 源文本 | 实际效果 |
|---|---|
| `x = 0x` | x=0（`0` 按十进制收，`x` 成独立裸名语句——已定义则 no-op） |
| `x = 0b` | x=0 |
| `x = 0o` | x=0 |
| `x = 0b3` | x=0（`b3` 成裸名语句；非二进制字符照收） |
| `x = 1e` | x=1（`e` 成裸名语句） |
| `x = 123abc` | x=123（`abc` 成裸名语句） |
| `y = 0x; print(y)` | 同上单行形态 |

对照：`x = 0x1F` 正常=31，`x = 0xG` 也静默（G 同样成裸名语句）——即**任何**
`<digits><标识符尾巴>` 都被拆成「十进制字面量 + 裸名表达式语句」。

## 根因方向

两处合力：
1. **词法**：`MatchHex`（lang/c/lexer/literal.cc:320 调用点）对 `0x`/`0b`/`0o` 前缀
   后零位数字的情形返回 0 → `FindLiteral` 回落到 `MatchDecimal`，把 `0` 当十进制收，
   前缀字母与后续字符留给下一个 token。
2. **语法**：裸名表达式语句（`x` 单独成句）在名字已定义时是合法 no-op —— 拆分出的
   碎片恰好落进这个合法洞里，掩盖了词法层的断裂。

## 期望

前缀后至少一位对应基数数字，否则报带位置的错误（如 "invalid numeric literal '0x':
expected hexadecimal digits"）；`123abc` 类数字-标识符粘连应报 "invalid numeric literal"
（C 族语言惯例），不应拆句静默。对照既有先例：`5.` 尾点浮点（issue #13）已按
「畸形数字必须显式拒绝」定案，本单是同一定案在基数前缀维度的缺口。

## 复现测试用例

`tests/fuzz/test_radix_prefix_silent_zero.al`（已落盘，RED 守卫：`.expected` 钉
「invalid numeric literal 编译错误」；当前 x=0 rc=0 假绿，`--only fuzz` 下 FAIL 记账）。

## 复现

```bash
printf 'x = 0x\nprint(x)\n' > /tmp/hex_empty.al && output/bin/al /tmp/hex_empty.al   # 0
printf 'x = 0b3\nprint(x)\n' > /tmp/bin_bad.al && output/bin/al /tmp/bin_bad.al       # 0
printf 'x = 123abc\nprint(x)\n' > /tmp/numglue.al && output/bin/al /tmp/numglue.al   # 123
```

## 下游影响

拼写错误（`0xFF` 漏 F、二进制串尾部带 2）静默变成 0/低位值 + 丢弃半截标识符，
错值沿程序传播；fuzzer 对该形态的每次命中都在吞真实缺陷信号（rc=0 视为通过）。
