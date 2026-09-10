# tofix Issue #11: 解析器递归深度上限（AL_PARSE_DEPTH，默认 1000）

- **红方修复**：2026-09-10
- **对应 issue**：`issue_11_parser_deep_nesting_sigsegv_20260909.md`（高，解析器健壮性/崩溃）
- **状态**：tofix（待蓝军验收）

## 根因

`parser.cc` 递归下降无任何深度计数：括号分组（ParseExpr→…→ParsePrimary→ParseGroupedExpr→ParseExpr）、数组/字典字面量、类型表达式（ParseTypeExpr 自递归）、语句块（ParseStmts→ParseIf→ParseStmts）沿互递归路径无界下降；深度嵌套输入栈溢出 SIGSEGV（macOS 8MB 栈 8000 层括号，Windows 1MB 栈 ~1000 层），无任何诊断。

## 修复内容（方案：所有者确认的「上限 1000 + AL_PARSE_DEPTH 可调 + /STACK 8MB」）

| 文件 | 变更 |
|---|---|
| `lang/c/parser/parser.h` | `kDefaultMaxNestingDepth = 1000`；`exprDepth_`/`stmtDepth_` 计数器 + RAII `DepthGuard`（超限走 `ReportNestingTooDeep`）；`maxNestingDepth_` 成员 |
| `lang/c/parser/parser.cc` | ① `ResolveMaxNestingDepth()`：`AL_PARSE_DEPTH` 环境变量，`strtol` 严格校验（整串消耗、≥1、≤1000000），非法值 stderr 警告 + 回退默认（不中断运行）；每个 Parser 实例读取（import/eval 一致）② `ReportNestingTooDeep()`：`expression or statement nesting too deep (limit N)` + 按 `exitOnParseError_` 策略 exit(1)/throw（eval/debug.printExpr 内嵌解析安全）③ **四个收口点**挂 guard：`ParseExpr`（括号/数组/字典/二元全经此）、`ParseUnary`（仅在实际消费一元运算符时计数——ParseUnary 兼作普通操作数路径，函数级挂点会把每层括号双计、上限减半，已修正）、`ParseTypeExpr`（`list[list[...]]` 类型参数自递归）、`ParseStmts`（if/while/for/class/try 体） |
| `lang/CMakeLists.txt` | MSVC `/STACK:8388608`：Windows 主线程栈 1MB → 8MB，与 macOS/Linux 对齐；深度计数器仍是本质守卫 |
| `A_LANG_SPECIFICATION.md` | §22 表新增「表达式/块嵌套深度」行；新增 §24.7 解析器调优（AL_PARSE_DEPTH 语义 + 非栈容量保证声明） |
| `tests/parser/test_deep_nesting_{graceful,ok}.env`（新增） | 固定 `AL_PARSE_DEPTH=1000`，防用户环境变量污染守卫判定（run.sh/run.ps1 均支持 per-test .env） |

栈安全论证（8MB 栈）：解析期 ~1KB/层（13 帧/层 × ~80B）× 1000 ≈ 1MB；编译期 CallExprHandler 链 ~0.3MB；AST 析构为全局平坦池零递归；VM 执行线性指令流无 C 栈递归。

## 验证记录（macOS arm64 / Apple M4，2026-09-10）

1. **守卫转正**：`test_deep_nesting_graceful`（50000 层括号）→ exit 1 + `expression or statement nesting too deep (limit 1000)` + caret，匹配 .expected；`test_deep_nesting_ok`（500 层括号/100 层数组/100 层块）保持通过（余量 2 倍）。
2. **四形态实测**：5000 层一元链（col 1000）、3000 层类型注解 `list[list[...]]`（col 5005）、5000 层 if 块嵌套（col 10001）、50000 层括号全部干净报错不崩溃。
3. **环境变量**：`AL_PARSE_DEPTH=100` → ok 守卫按 100 层报错；`=2000` → graceful 按新限报错（col 2005）；`=abc`/`=0` → 警告 + 回退默认；=1 → 平面表达式报错。注意：已缓存 `.alc` 的模块不重新 parse（缓存命中天然绕过该限制，与词法行为一致）。
4. **全套件**：751 项 / 732 过 / 19 失败（= 基线 725 + graceful 守卫转正；剩余 = #12/#13 RED + 11 个阶段 4 RED + 6 个 issue #24）。SPEC 349/349。`ut/cli` 一次瞬态失败（spawn 密集 e2e，10s 超时边缘；复跑通过，基线与手工复验均 PASS）。
