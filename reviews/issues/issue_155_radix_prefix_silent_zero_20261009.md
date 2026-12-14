# Issue #155: [lexer/编译器/中高] `x = 0x` 静默赋 0：空基数前缀回落十进制，剩余字符变成裸名语句

- 分类: 词法和编译器的静默误收：畸形数字字面量与语句隐式分割两处共同造成
- 风险: 中-高。没有警告也没有错误，程序语义却被改变：`0x` 变成 0，后续字符变成独立语句。
  这是 fuzzer 高频命中的形态；同族的 `0b`/`0o`/`1e`/`123abc` 同样全部静默通过。
- 日期: 2026-10-09
- 状态: resolved。2026-10-10 审计方验收通过：守卫回归跑 2 轮，六种非法形态的探针全部拒绝，合法形态不受影响；SPEC §2.1 核实 0b/0o/1_000 本来就属于非法写法。原记录：词法层显式拒绝空基数前缀与数字-标识符粘连。

## 修复记录

两处词法修复都在 lang/c/lexer/literal.cc，复用 issue #13 尾点浮点已有的 `TokenType_InvalidString` 带位置错误通道：

- 空基数前缀：`MatchHex` 在 `0x`/`0X` 后面没有任何数字时不再返回 0 回落 `MatchDecimal`，而是记录 `RadixPrefixNoDigits`，报错 `invalid numeric literal '0x': expected hexadecimal digits after the prefix`。
- 数字与标识符粘连：`MatchDecimal` 在数字跨度后紧跟标识符字符（`123abc`、`0b1010`、`0o17`、`1e`、`1e+`、`1excel`）或指数部分解析失败结尾时记录 `DigitIdentifierGlue`；`FindLiteral` 对十六进制尾部粘连（`0x1G`、`0xFF_`）同样拒绝，报 `invalid numeric literal '<span>'`。`pos > 0` 守卫保证以标识符开头的 token（`x18`）不受影响。

验证结果：全部缺陷形态（`0x`/`0X`/`0b3`/`0o17`/`123abc`/`1e`/`1e+`/`1excel`/`0x1G`/`0xg`/`0xFF_`）都带位置报错且 rc=1；合法形态（`0x1F`/`0Xff`/`0xDEADBEEF`/`1e18`/`1.5e-3`/`0.5`/`0e5`/`42`/`0`）全部照常解析。`tests/fuzz/test_radix_prefix_silent_zero` 由 RED 转 GREEN；`--only fuzz,lexer,parser,error,error_lineno` 中 lexer/parser/error 全绿，fuzz 剩余的 4 个 FAIL 是 #156-#160 尚未修复的 RED 守卫。SPEC §2.1 字面量校验段已补记这两条新的编译错误规则。

## 现象

```al
x = 0x
print(x)     # 输出 0 —— 期望：语法错误
```

rc=0，没有任何诊断输出。同族形态用 fuzzer 语料逐项验证，实测全部静默通过：

| 源文本 | 实际效果 |
|---|---|
| `x = 0x` | x=0。`0` 按十进制解析，`x` 成为独立的裸名语句；名字已定义时是 no-op |
| `x = 0b` | x=0 |
| `x = 0o` | x=0 |
| `x = 0b3` | x=0。`b3` 成为裸名语句；非二进制字符照样被接受 |
| `x = 1e` | x=1。`e` 成为裸名语句 |
| `x = 123abc` | x=123。`abc` 成为裸名语句 |
| `y = 0x; print(y)` | 与上相同，只是写成单行 |

对照：`x = 0x1F` 正常得到 31；`x = 0xG` 同样静默，G 也变成裸名语句。也就是说任何
`<digits><标识符尾巴>` 形式的写法都会被拆成「十进制字面量 + 裸名表达式语句」。

## 根因方向

两处共同造成：
1. 词法：`MatchHex`（lang/c/lexer/literal.cc:320 调用点）在 `0x`/`0b`/`0o` 前缀
   后面没有数字时返回 0，`FindLiteral` 于是回落到 `MatchDecimal`，把 `0` 按十进制
   收下，前缀字母和后续字符留给下一个 token。
2. 语法：裸名表达式语句（`x` 单独成句）在名字已定义时是合法的 no-op。拆分出来的
   碎片恰好落进这个合法的语法形态里，掩盖了词法层的断裂。

## 期望

前缀后至少一位对应基数数字，否则报带位置的错误（如 "invalid numeric literal '0x':
expected hexadecimal digits"）；`123abc` 类数字-标识符粘连应报 "invalid numeric literal"
（C 族语言惯例），不应拆句静默。对照既有先例：`5.` 尾点浮点（issue #13）已按
「畸形数字必须显式拒绝」定论，本单是同一定论在基数前缀维度上的缺口。

## 复现测试用例

`tests/fuzz/test_radix_prefix_silent_zero.al`（已提交进仓库，作为 RED 守卫：`.expected`
期望 "invalid numeric literal 编译错误"；当前行为是 x=0 且 rc=0，属于假绿，`--only fuzz`
下记为 FAIL）。

## 复现

```bash
printf 'x = 0x\nprint(x)\n' > /tmp/hex_empty.al && output/bin/al /tmp/hex_empty.al   # 0
printf 'x = 0b3\nprint(x)\n' > /tmp/bin_bad.al && output/bin/al /tmp/bin_bad.al       # 0
printf 'x = 123abc\nprint(x)\n' > /tmp/numglue.al && output/bin/al /tmp/numglue.al   # 123
```

## 下游影响

拼写错误（`0xFF` 漏掉 F、二进制串尾部带 2）会静默变成 0 或低位值，同时丢弃剩下半截
标识符，错误数值沿程序继续传播。fuzzer 每次命中这个形态都因为 rc=0 而视为通过，
真实的缺陷信号被丢掉。
