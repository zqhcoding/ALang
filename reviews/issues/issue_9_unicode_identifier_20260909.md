# Issue #9: 标识符不支持 Unicode 字母（词法层 ASCII-only）

- **分类**：词法/语言特性缺失（与 SPEC 不一致）
- **风险等级**：中
- **日期**：2026-09-09
- **状态**：resolved（2026-09-10 审计方验收通过，见 tofix_issue_9_resolved.md）
- **发现阶段**：阶段 3（词法与语法解析专项）

## 现象

任何包含非 ASCII 字节的标识符（变量名、函数名、类名、参数名等）在词法阶段被拒绝：

```
$ ./output/bin/al tests/lexer/test_unicode_identifier.al
tests/lexer/test_unicode_identifier.al:15:1: unrecognized character '▒'
    π = 3
    ^
```

进程 `exit(EXIT_FAILURE)`（exit 1）。字符串字面量 / f-string / 注释 / bytes 中的 UTF-8 内容均正常（字节透明透传），仅标识符受限。

## 复现测试用例

- `tests/lexer/test_unicode_identifier.al` — 当前预期失败（RED 守卫）。
  覆盖：Unicode 字母作为首字符（`π`）、ASCII 后接 Unicode（`xα`）、CJK 标识符（`函数`）、混合形式（`a1β_c`）、Unicode 函数名（`平方()`）、码位级大小写敏感（`π` vs `Π`）。
  修复后该守卫应转为通过（exit 0，输出 `unicode identifier PASS`）。

## SPEC 引用

- 概述「标识符命名规则」（A_LANG_SPECIFICATION.md，本次已刷新）：「**Unicode**：支持。标识符可包含 Unicode 字母（UTF-8 编码，首字符亦可为 Unicode 字母）；关键字仍为 ASCII」
- §28.1 标识符命名规则（同次刷新）：「**支持 Unicode 字母**（UTF-8 编码；关键字仍为 ASCII）。模块/目录命名暂仍限定 ASCII」
- 仓库根 `AGENTS.md`「TODO: Support Unicode in Lexer/Parser」早已列明该特性为计划项（「The lexer/parser currently rejects non-ASCII characters in source code (identifiers, operators...)」）。因此这一缺失是已排期特性尚未实现，不是有意设计。

刷新前 SPEC 曾写「Unicode：不支持，仅限 ASCII 字符」。按照文档跟实现现状对齐的流程，
那句描述反映的是实现现状而非设计意图。经确认这是特性缺口，SPEC 已按目标状态刷新，
本 issue 跟踪实现差距。

## 源码证据

1. `lang/c/lexer/identifier.h:23-43` — `MatchName()` 仅接受 `[a-zA-Z_]` 首字符与 `[a-zA-Z0-9_]` 后续字符；字节 ≥ 0x80 一律返回 0（不匹配）。
2. `lang/c/lexer/lexer.cc:342-353` — `TokenInLine()` 末尾的兜底路径：未匹配任何 token 类别时报 `unrecognized character '<byte>'` 并 `exit(EXIT_FAILURE)`。
3. `lang/c/lexer/keyword.cc` — 关键字匹配先于标识符匹配（`lexer.cc:310`）。现有实现按完整词边界匹配（`tests/basic/test_keyword_prefix_identifiers.al` 证明 `ifx` 不误匹配 `if`），但其边界判断大概率只覆盖 ASCII 标识符字符集。修复时需一并覆盖 UTF-8 字节，否则 `ifπ` 这类形式可能被拆成关键字 `if` 加无效字节。
4. 列号/caret 渲染为字节偏移（`lexer.cc:351` 直接输出原始字节），非 ASCII 报错时 caret 会错位，字节也以转义形式显示。这一项随本修复一并处理（列号按码位计算，或至少按完整 UTF-8 序列显示）。

## 危害

- ALang 文档/社区以中文为主，非 ASCII 标识符是该用户群体的刚需；当前任何中文命名直接编译失败。
- 报错信息 `unrecognized character '▒'` 呈现转义字节，用户难以定位。

## 修复方案建议（供开发者合入）

1. `MatchName()`（identifier.h）：字节 ≥ 0x80 时按 UTF-8 解码——合法序列（C2-F4 引导 + 80-BF 连续字节，拒绝过长编码/代理区/超 U+10FFFF）整体作为一个标识符字符消费；非法 UTF-8 字节维持现有 `unrecognized character` 报错（保持「非法输入明确报错」语义）。ASCII 快速路径不变。
2. 关键字匹配词边界判断（keyword.cc）：把 UTF-8 连续字节（0x80-0xBF）视为标识符字符的一部分，保证 `ifπ` 整体是一个标识符而非 `if` + 垃圾。
3. 报错列号/caret：非 ASCII 场景按码位（或至少按完整字符）计算列宽。
4. 改动范围限定为标识符。模块/目录命名维持 ASCII（SPEC 已明示）；字符串字面量已字节透明，无需改动。
5. 验收标准：`tests/lexer/test_unicode_identifier.al` 转为通过；`tests/basic/test_keyword_prefix_identifiers.al` 及全部现有套件无回归。

## 关联

- AGENTS.md「TODO: Support Unicode in Lexer/Parser」
- 阶段 3 计划测试目标「非法字符（Unicode TODO）」
