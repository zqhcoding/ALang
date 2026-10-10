# Issue #166 — [parser/高] 未闭合调用被静默接受：语句位调用整体丢弃、赋值位把裸 callee 赋给目标（零诊断的语义改写）

- **分类**: 解析器（调用实参列表 × 行尾静默终止）
- **风险**: **高**（一个字符的笔误（漏写 `)` / 行尾注释吞掉闭括号）静默改写
  程序语义：断言与副作用整体蒸发、函数对象被当值赋出——零诊断；对照同形态
  的列表/字典字面量未闭合会响亮报错，唯独调用形态静默）
- **日期**: 2026-10-09
- **状态**: resolved（2026-10-10 蓝军验收通过（守卫 ×2 轮绿 + path 假绿修复生效 + 合法续行形态不误伤探针）。原记录 2026-10-10：ParseCallArgs 两处静默出口改为响亮编译错误；详见文末修复记录）

## 现象（实测，release）

```al
print("A"            # 未闭合调用（无注释）
print("B")           # 正常打印 B
x = abs(-5           # 未闭合调用 + 赋值
print("x =", x)      # 打印 "x = intrinsic:0x600000000015"
```

- `print("A"` → 语句**整体静默丢弃**（无输出、无警告、rc=0）。
- `x = abs(-5` → **x 被赋为 abs intrinsic 对象本身**（后续使用在远离病因处
  爆类型错）。
- 字节码证据（`al -c`）：`print("A"` 行编译为 `LoadIntrin 11 (print); PopTop`
  ——callee 单独成裸名表达式语句后立即丢弃，实参与调用指令全部不存在。
- 注释交互（最自然触发形态）：`assert(ra == N * (N - 1) // 2, "msg")` /
  `print("expr:", N * (N - 1) // 2)` ——`//`/`#` 行注释吞掉闭括号后同形态
  静默丢弃；Python 肌肉记忆（`#` 可在括号内任意出现）使该笔误高发。
  **`assert(...)` 被静默删除 = 守卫假绿**，是本缺陷的最坏放大器。
- 跨行续行对照（**必须保留的合法形态**）：`r = foo(1, // 注释\n    2)` 正常
  求值——实参列表内行尾后接 `,` 时续行；`foo(1\n + 2)` 形态亦不应误伤。
- 边界：`x = (1 + 2 // c` 报 `can not handle token: (`（响亮）；`a = [1, 2`
  + 次行报 `invalid list ending` + rc=1（响亮）——**唯独调用形态静默**，
  行为不一致本身即缺陷证据。

## 复现测试用例

`tests/parser/test_unterminated_call_silent_drop.al` + `.expected`（RED
守卫，已落盘）：三个未闭合调用形态（裸语句丢弃 / intrinsic 赋值 / 注释吞
括号），`.expected` 钉 `// EXIT_CODE=1` + `unterminated call, expected ')'`。
当前实测：编译零错误通过、输出与 expected 不符（RED）。

## SPEC 引用

- §6.3.1（基本调用）：调用语法为 `name(args)`，闭合括号是语法必需——
  缺失必须编译报错，无「行尾隐式闭合」语义。
- §1.1（注释）：注释只是词法忽略，无权终结或改写其后的语法结构。
- 概述「标识符命名规则」外无任何「裸名表达式语句」的合法语义记载——
  `LoadIntrin + PopTop` 形态不应作为语句合法存在（或至少需 -Wunused 检查）。

## 源码证据（行为定性）

- 解析器在实参列表内期待 `,`/`)` 时遇行尾：静默终止调用、已解析实参
  丢弃、callee 以裸名表达式收尾（`lang/c/parser/` 调用解析路径；
  `al -c` 字节码 `LoadIntrin(assert); PopTop` 为直接证据）。
- 同文件其他未闭合形态走 `can not handle token` / `invalid list ending`
  错误路径（响亮）——调用路径的静默恢复是唯一例外。

## 危害

- 静默语义改写：断言/副作用蒸发（守卫假绿、逻辑无声缺失）、函数对象
  被赋值给目标（延迟爆错、归因困难）。
- 高频笔误面：行尾 `//`/`#` 注释吞闭括号（跨语言习惯）+ 手写漏括号。
- 与 #122（顶层早退守卫假分支）同属「静默改写控制流/语句」家族，但
  触发是纯语法笔误，无需特殊结构组合。

## 修复方向（建议）

- 实参列表解析在语句边界（行尾不再续行 / EOF）仍未闭合时，报
  `unterminated call, expected ')'` 编译错误（对齐列表字面量既有
  `invalid list ending` 行为）；跨行续行（行尾为 `,` 或表达式明确
  未完）语义保持不变。
- 可选加固：裸 callee 表达式语句（`LoadIntrin/LoadName + PopTop` 无调用）
  给编译警告——捕获其他静默丢弃残留面。

## 修复记录（2026-10-10）

`ParseCallArgs`（lang/c/parser/parser.cc）的两处静默出口改为响亮编译错误
（`exit(EXIT_FAILURE)`，与列表字面量 `invalid list ending` 同型）：

1. 实参循环内：已解析实参后遇既非 `,`、非 `)`、又无关键字续行的 token
   ——原 `else if (!seenKeyword) break;` 静默终止调用。现报
   `unterminated call, expected ')'. unrecognized token: <token>`（沿用
   本仓 fatal 信息的 warning: 前缀风格）。
2. 循环后 `)` 缺失兜底（`foo(` 后首个 token 即不可作实参起始，如
   `foo(, ...)`）——原静默 `return nullptr` 降级裸名。现报同款错误。

合法形态保持不变（显式验证）：`,` 行尾续行、行尾 `//` 注释后续行、
`(` 后换行实参、关键字实参无逗号续行（initializer 风格）、`ParseExpr`
跨行二元续接（`foo(1\n + 2)`）、`(` 起新语句的新行守卫
（`foo\n(x).bar()`）。

验证：守卫 `tests/parser/test_unterminated_call_silent_drop.al` +
`.expected` 转绿（三形态全部 `unterminated call, expected ')'` +
EXIT_CODE=1）；parser/lexer/basic/functions/control_flow/class 六类
231×2 轮全绿。字节码形态 `LoadIntrin + PopTop` 语句位静默丢弃不再可达。
