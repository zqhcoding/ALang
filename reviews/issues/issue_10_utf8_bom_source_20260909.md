# Issue #10: 词法分析器拒绝带 UTF-8 BOM 的源文件（与语言内其他 BOM 处理不一致）

- **分类**：词法健壮性 / 跨平台互操作
- **风险等级**：中
- **日期**：2026-09-09
- **状态**：resolved（2026-09-10 审计方验收通过，见 tofix_issue_10_resolved.md）
- **发现阶段**：阶段 3（词法与语法解析专项）

## 现象

以 UTF-8 带 BOM（Byte Order Mark，字节顺序标记，前导 `EF BB BF`）保存的 `.al` 源文件无法编译：

```
$ ./output/bin/al tests/lexer/test_utf8_bom.al
tests/lexer/test_utf8_bom.al:1:1: unrecognized character '▒'
    ﻿#!al
    ^
```

进程 exit 1。不带 BOM 的同一文件正常。

## 复现测试用例

- `tests/lexer/test_utf8_bom.al` 当前预期失败（RED 守卫）。文件字节级以 `EF BB BF` 开头，内容为普通赋值加 assert。修复后应 exit 0 并输出 `bom PASS`。

## 不一致性证据（语言内部已有三处「剥 BOM」行为）

1. VM 标准输入路径：`lang/c/vm/vm.cc:389-401` `StripStdinBom()`，注释明言「the language should treat input identically regardless of whether it carries one」（.NET StreamWriter 等父进程会带 BOM 管道输入）。
2. `fs.readFile`：SPEC §12.3 边界情形「文件含 BOM 头自动剥离」。
3. SPEC §12.4 stdlib 源码模块节（A_LANG_SPECIFICATION.md:7211）同样声明 BOM 剥离。

唯独源文件加载（词法分析器）不剥离 BOM。同一语言对同一编码前导出现了第四种互相矛盾的行为。

## 危害

- Windows 生态默认产出带 BOM 的 UTF-8（记事本、PowerShell 5.1 的 `Out-File`、部分 VS/SSMS 配置）。用户从 Windows 工具链得到的 `.al` 文件全部无法编译。报错 `unrecognized character '▒'` 也难以理解。
- 与 AGENTS.md 的跨平台支持目标冲突。

## SPEC 引用

- §17.5「源文件编码」（本次新增）：「文件首行行首的 UTF-8 BOM（EF BB BF）会被词法分析器自动跳过」。这是按 `fs.readFile`/stdin 的既有原则把源文件纳入同一行为。
- §12.3 `fs.readFile` BOM 剥离（A_LANG_SPECIFICATION.md:7211）。

## 源码证据

- `lang/c/lexer/lexer.cc:364-388` — `Lexer::ReadLine()`：`std::getline` 直接读入首行，没有 BOM 跳过逻辑。首字节 `0xEF` 落入 `TokenInLine()` 的保底路径 `lexer.cc:349-353`，报 `unrecognized character` 并 `exit(EXIT_FAILURE)`。

## 修复方案建议（供开发者合入）

1. `Lexer::ReadLine()`：首次读入（`lineno_ == 0`）时若行首为 `EF BB BF` 则跳过 3 字节（等价于 `StripStdinBom` 的三行实现）；文件/string 双来源（`sourceFileStream_` / `sourceStringStream_`）都要覆盖。
2. 范围：仅首行行首的 BOM；正文中途出现的 `EF BB BF` 维持现状（不引入新语义）。
3. 验收标准：`tests/lexer/test_utf8_bom.al` 转正；BOM + `#!al` shebang 共存场景通过；全套件无回归。

## 关联

- 阶段 3 计划测试目标「非法字符」「字符串边界」
- Issue #9（Unicode 标识符）。两者同属「源文件 UTF-8 支持完整性」主题，但根因独立。
