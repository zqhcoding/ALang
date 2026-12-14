# tofix Issue #10: 词法分析器剥离 UTF-8 BOM 源文件前导

- **开发方修复**：2026-09-10
- **对应 issue**：`issue_10_utf8_bom_source_20260909.md`（中，词法健壮性/跨平台互操作）
- **状态**：tofix（待审计方验收）

## 根因

`Lexer::ReadLine()`（lang/c/lexer/lexer.cc:407-431）`std::getline` 直接读入首行，无 BOM 剥离；首字节 `0xEF` 落入 `TokenInLine()` 后备路径报 `unrecognized character` 并 exit 1。语言内其余三条输入路径（VM stdin `StripStdinBom`、`fs.readFile`、stdlib 源码模块）均剥 BOM，唯独源文件加载路径不剥，是第四种自相矛盾行为。Windows 工具链（记事本、PowerShell 5.1 `Out-File`、部分 VS 配置）默认产出带 BOM 的 UTF-8。

## 修复内容

| 文件 | 变更 |
|---|---|
| `lang/c/lexer/lexer.cc` | `ReadLine()` 末尾（`++lineno_` 前）：`lineno_ == 0` 且行首 3 字节为 `EF BB BF` 时 `line_.erase(0, 3)`。文件流与字符串流两个来源同时覆盖（剥离逻辑在 if/else 汇合处）。仅首行行首；正文中的 BOM 维持现状（不引入新语义） |
| `lang/common/common.h` | `ReadSourceLine()` 对第 1 行同步剥 BOM。错误 caret 渲染重读源行时与词法器所见行对齐，BOM 文件行 1 报错 caret 不偏移 3 格 |

设计取舍：BOM + `#!al` shebang 共存天然工作（shebang 无特殊处理，`#` 即行注释）；剥离位于 token 化之前，indent/skipWhiteSpace 逻辑不受影响。

## 验证记录（macOS arm64 / Apple M4，2026-09-10）

1. **守卫转正**：`tests/lexer/test_utf8_bom.al`（字节级 `EF BB BF` + `#!al` 共存）exit 0，输出 `bom PASS`。
2. **全套件**：`bash tests/run.sh --single` → 724 项 / 714 过 / 10 失败 = 基线 713 + 本守卫转正。剩余失败为 4 个未修复的 RED 守卫（#9/#11/#12/#13）+ 6 个 issue #24（上游引入的 macOS stdin EOF/readLine 问题，见 `issue_24_stdin_eof_hang_readline_rawbytes_20260910.md`，与本修复无关。Linux 上 6 个 io 测试全绿，证实是 macOS kqueue 的平台差异）。
3. **SPEC**：347/347（§17.5 源文件编码已由审计方先行刷新，无需再改）。
