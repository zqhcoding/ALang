# Issue #11: 解析器递归无深度上限——深度嵌套输入触发 SIGSEGV（段错误），而非编译错误

- **分类**：解析器健壮性（崩溃）
- **风险等级**：高
- **日期**：2026-09-09
- **状态**：resolved（2026-09-10 蓝军验收通过，见 tofix_issue_11_resolved.md）
- **发现阶段**：阶段 3（词法与语法解析专项）

## 现象

深度嵌套的**合法形态**表达式/块（以及更浅的畸形输入）使解析器栈溢出，进程以 SIGSEGV（shell 报告 exit 139）终止，无任何诊断信息——违背「非法输入明确报错不崩溃」的阶段判定标准。

本机（macOS arm64，Apple M4，主线程栈 8MB）实测阈值：

| 嵌套形态 | 通过 | 段错误 |
|---|---|---|
| 括号表达式 `((((…1…))))` | 7000 | **8000** |
| 数组字面量 `[[[…7…]]]` | 5000 | **20000** |
| 语句块 `if true { … }` 嵌套 | 5000 | **20000** |

**平台差异关键点**：构建未设置 `/STACK`（CMakeLists.txt / build.ps1 均无），Windows MSVC 默认主线程栈 1MB——同样的崩溃在 Windows 上预计出现在 **~1000 层括号** 量级，远低于 macOS/Linux。仓库内现有测试均远低于该深度，故套件目前未暴露。

## 复现测试用例

- `tests/parser/test_deep_nesting_graceful.al`（+`.expected`）— **当前预期失败（RED 守卫）**：50000 层嵌套括号。`.expected` 期望 `EXIT_CODE=1` + 错误信息含 `nesting too deep`；当前 SIGSEGV(139) 不匹配 → 套件计为失败，直至开发者落地深度上限后转正。
- `tests/parser/test_deep_nesting_ok.al` — **正向伴随测试（当前已通过）**：500 层括号、100 层数组字面量 + 下标访问、100 层语句块，深度留有 1MB 栈平台的充分余量；确保修复不会「一刀切」把合法深度也拒掉。

## SPEC 引用

- SPEC 未定义嵌套深度上限（§17.2 代码块、§16.1 配对符号均无相关描述）。本 issue 属「实现崩溃」而非 SPEC 冲突；修复落地后建议在 SPEC §22（数值限制表）补一行「表达式/块嵌套深度上限 N（词法/解析器限制）」，N 由开发者按实现定夺。

## 源码证据

- `lang/c/parser/parser.cc`（2383 行）为递归下降实现：括号分组、数组/字典/集合字面量、语句块嵌套均沿 `ParseExpr → ParsePrimary → ( … ) → ParseExpr`、`ParseBlock → statement → ParseBlock` 等互递归路径无界下降；全文无任何递归深度计数/上限检查（对比：JIT trace 有 1024 上限、解释器调用深度有 Frame 扩容机制，唯独 AST 解析裸奔）。
- 崩溃点为栈溢出（macOS 实测 8000 层 × 每层数个栈帧），`exit()` 错误路径根本来不及执行。

## 危害

1. **崩溃无诊断**：用户拿到的是静默段错误，无行号/caret（对比：所有词法/解析错误均有 `file:line:col` + caret）。
2. **fuzz 攻击面**：阶段 8 计划「深度嵌套 AST（栈溢出）」变异场景可直接命中；任何自动化生成器/压缩过的代码都可能触发。
3. **平台不一致**：Windows 1MB 栈下合法深层代码也会崩。

## 修复方案建议（供开发者合入）

1. `Parser` 增加成员 `exprDepth_`/`blockDepth_`（或统一 `depth_`），在括号分组、下标/切片、数组/字典/集合字面量、语句块、一元链递归入口 `++`/RAII 递减；超过上限（建议 512–1000，兼顾 Windows 1MB 栈）时走现有 `ReportError` 路径报 `expression/block nesting too deep (limit N)` 并 exit(1)——与词法错误同形态（file:line:col + caret）。
2. 上限值需在 Windows（1MB 默认栈）实测下留 ≥2x 余量；如需更高上限可同步用 `/STACK`（MSVC）/ `ulimit -s` 或子线程解析抬底，但**深度计数器仍是必须的**（栈抬底不改变无界递归本质）。
3. 验收标准：`test_deep_nesting_graceful.al` 转正（exit 1 + 指定错误模式）；`test_deep_nesting_ok.al` 保持通过；全套件无回归；ASan 构建下无新错误。

## 关联

- 阶段 3 计划测试目标「深度嵌套 AST（栈溢出）」、完成判定「非法输入明确报错不崩溃」
- 阶段 8 fuzz 计划「深度嵌套 AST」场景（本 issue 提前收口最高危形态）
