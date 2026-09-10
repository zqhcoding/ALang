# tofix Issue #9: 标识符支持 Unicode 字母（XID 字符类 + 严格 UTF-8 校验）

- **红方修复**：2026-09-10
- **对应 issue**：`issue_9_unicode_identifier_20260909.md`（中，词法/语言特性缺失）
- **状态**：tofix（待蓝军验收）

## 根因

`MatchName()`（lang/c/lexer/identifier.h）仅接受 `[a-zA-Z0-9_]`，任何非 ASCII 字节落入 `unrecognized character` 致命路径；关键词边界判断（keyword.cc）不识别 UTF-8 连续字节，`ifπ` 会被拆成关键字 `if` + 垃圾字节。

## 修复内容（设计方案：蓝军/所有者确认的 XID 全表方案）

| 组件 | 变更 |
|---|---|
| `lang/common/gen_unicode_tables.al`（新增，ALang 编写） | 从 Unicode 16.0.0 UCD（DerivedCoreProperties.txt 的 XID_Start/XID_Continue + EastAsianWidth.txt 的 W/F）生成区间表；区间单调校验 + 相邻合并；用法见脚本头注释（UCD 文件不进 repo，产物进 repo） |
| `lang/common/xid_tables.h`（生成，34KB） | kXidStartRanges（684 区间）/ kXidContinueRanges（800 区间）+ `IsXidStart`/`IsXidContinue` 二分查找 |
| `lang/common/eaw_tables.h`（生成，3.5KB） | kEawWideRanges（122 区间）+ `UnicodeDisplayWidth`（East-Asian Wide/Fullwidth = 2 cell） |
| `lang/common/utf8.h`（新增） | UTF-8 解码单一实现：`DecodeUtf8Sequence`（严格 RFC 3629：拒绝过长/代理区/超 U+10FFFF/截断/坏连续字节）、`Utf8CharByteLen`、`ValidSeqLenAt`（自 gc.h 收编，VM 侧 `#include` 委托，行为零变化） |
| `lang/c/lexer/identifier.h` | `MatchName`：ASCII 快路径 + 非 ASCII 解码后查 XID_Start（首字符）/ XID_Continue（后续）；非法序列返回 0 → 走 `unrecognized character` |
| `lang/c/lexer/keyword.cc` | 关键词边界：下一字符解码为合法 XID_Continue 亦视为标识符字符 → `ifπ` 整体标识符；`if©`（© 为 So 符号）则 `if` 保持关键字并在 © 处精确报错 |
| `lang/c/lexer/lexer.cc` | `unrecognized character` 诊断增强：≥0x80 字节显示 `\xNN` 序列；合法序列附 `(U+XXXX)`，非法序列附 `(invalid UTF-8 sequence)` |
| `lang/common/common.h` | Tier 2 caret：`DisplayWidthRange`（合法 UTF-8 按 East-Asian 宽度、非法字节 1 cell）用于 caret 对齐；打印的 `line:col` 数字保持字节偏移（tooling 兼容）。组合标记按 1 cell（零宽建模明确不做） |
| `A_LANG_SPECIFICATION.md` | 概述「标识符命名规则」+ §28.1 精化为 XID 方案语义（含不规一化声明、Cf 拒绝、`ifπ` 词法形态） |
| `AGENTS.md` | 「TODO: Support Unicode」改为完成状态 + 表再生成说明 |

设计取舍（讨论定案）：XID 全表 vs 任意 UTF-8（XID 拒绝隐形字符/符号吸收、错误边界锐利，所有者选定）；caret Tier 2（终端宽度）vs Tier 1（码位）（所有者选定 Tier 2）；表生成按 dogfooding 规则用 ALang 编写（期间发现并绕过 `"""` 为三引号注释、`int/int→float` 两个语言语义点，未阻塞）。

## 验证记录（macOS arm64 / Apple M4，2026-09-10）

1. **守卫转正**：`tests/lexer/test_unicode_identifier.al`（π/xα/CJK/混合/函数名/码位级大小写）exit 0。
2. **新增守卫全绿**：`test_keyword_utf8_boundary.al`（`ifπ`/`whileβ` 标识符化 + ASCII 前缀回归）、`test_disallowed_symbol_identifier.al`(+`.expected`，`if©` → `unrecognized character '\xc2\xa9' (U+00a9)` exit 1)、`test_invalid_utf8_identifier.al`(+`.expected`，孤立 0x80 → `(invalid UTF-8 sequence)` exit 1)、`tests/lexer/test_unicode_error_caret.al`(+`.expected`，Tier 2 形态)。
3. **新增 UT**：`tests/ut/unicode/test_unicode_tables.cc` —— 表边界 25+ 断言（π/你/é/汉字正、数字/组合标记/零宽/双向控制符/≠/emoji 负、四种字节长解码、过长/代理/截断/F5-F7 拒绝、ValidSeqLenAt 原始字节策略不丢字节、DisplayWidth CJK=2/π=1、DisplayWidthRange 混合宽度前缀）全过。
4. **全套件**：751 项 / 731 过 / 20 失败 = 基线 725 + 本守卫转正 + 5 个新测试全绿；剩余失败为 3 个未修复 RED 守卫（#11/#12/#13）+ 11 个阶段 4 RED（上游）+ 6 个 issue #24（macOS 专属，用户自行处理）。SPEC 349/349。
5. **既有回归**：`test_identifier_rules.al`、`test_keyword_prefix_identifiers.al`、`test_string_edges.al` 等词法类别全过；gc.h 函数搬迁后 VM 全套无回归。
