# 设计立项：als（ALang language Server）

- **状态**: 立项（M1 前端容器化未开始；TIDE 客户端的消费接口已就绪）
- **日期**: 2026-11-04
- **分类**: 工具链 / 语言智能
- **定位**: ALang 官方语言服务器——clangd 的 ALang 等价物。与解释器共用同一
  前端（lexer/parser/compiler），语义同源；LSP 3.17 over stdio；任何 LSP
  客户端可用（TIDE 为首个消费者，消费契约见 tide 仓 `docs/design/06-LSP.md` §10）。
- **风险等级**: 高（M1 前端容器化触及 191 处 `exit(EXIT_FAILURE)`，可能回归解释器）
- **前置**: 无上游阻塞；`sys.executable`/`AL_APP_DIR` 已支撑随包解析（TIDE 侧）。

---

## 1. 名称与形态

| 项 | 值 |
|---|---|
| 二进制 | `als`（ALang language Server），`output/bin/als`，Windows `als.exe` |
| 构建 | `lang/CMakeLists.txt` 新增 target `als`，链接与 `al` 相同的 `ALANG_OBJ` |
| 兄弟命名 | `al` 执行 / `als` 服务；stdin 为 TTY 且无 LSP 输入 → 打印提示退出（护栏） |
| 子命令 | `als --check <file>`（JSON 诊断）、`als --gen-stubs --out <dir>` |
| serverInfo | `{"name": "als", "version": LANG_VERSION}` |

## 2. 架构

```
lang/lsp/
  main.cc               stdio 事件循环、生命周期、TTY 护栏
  jsonrpc.{h,cc}        Content-Length 分帧 + JSON-RPC 2.0（复用 modules/json 已 vendored 的 cJSON）
  protocol.{h,cc}       LSP 类型/序列化、capabilities
  document.{h,cc}       打开文档、版本、全量同步、200ms 防抖
  position.{h,cc}       字节列 ↔ UTF-8/UTF-16、CRLF/tab
  frontend.{h,cc}       解析 + 诊断（复用 lexer/parser/compiler；不初始化 VM、不写 .alc）
  index.{h,cc}          符号/引用/工作区索引 + stub/manifest 索引
  workspace.{h,cc}      根目录、模块解析（镜像解释器：入口目录/AL_MODULE_PATH/相对 import/stdlib）、watcher
  features/*.cc         hover/definition/references/completion/signature/symbols/rename/
                        code_actions/formatting/folding/semantic_tokens/inlay/hierarchy
  formatter.{h,cc}      保留注释的 token/AST formatter
tests/lsp/              ALang 编写的 LSP 一致性测试（真实 stdio 拉起 als）
```

进程/并发：单线程请求循环（分析在主线程）；watcher 独立线程只投递事件；
`$/cancelRequest` 丢弃过期请求；`$/progress` 汇报索引重建；**运行时不 dlopen
原生模块**（stub/manifest 在构建/打包期由子进程生成，server 只读文件）。

## 3. M1 前置改造（硬前置）

1. **错误容器化**（最大风险）：lexer 11 / parser 72 / compiler 106 / common 2 处
   `exit(EXIT_FAILURE)` → `DiagnosticSink`（severity/code/range/message/related）
   + `FrontendFatal` 异常；分 lexer→parser→compiler 三批提交；CLI 顶层捕获后
   退出码/stdout 输出逐字节不变；RAII 清理 AST/符号池（长驻进程不泄漏）。
2. **错误恢复**：语句级跳过/重同步（缩进语法边界），单文件多诊断（上限 50），
   级联抑制。
3. **可复用前端**：`Frontend::Parse(path|text)` → AST + tokens + diagnostics；
   模块解析只读（入口目录/AL_MODULE_PATH/相对 import/stdlib），循环 import
   可分析，不写 `.alc`。
4. **类型感知**：不重构 codegen——Compiler 分析模式（或跑一次丢弃输出的编译），
   回调记录 `(ExprConstPtr, InferredType)`。
5. **stub 生成**：`als --gen-stubs --out <dir>`，产出 `stdlib/.stubs/` 声明
   （函数 arity/argNames、原生类属性）+ VM 内建方法/intrinsics manifest；
   dlopen 仅发生在生成期子进程。类型/文档元数据后续经可选模块 API 扩展补齐。
6. **文档注释**：声明上方连续 `#` 注释块即文档（写入 SPEC 后 hover/补全消费）。

## 4. 能力矩阵与里程碑

| 里程碑 | 能力 | 验收门 |
|---|---|---|
| M1 | 前端容器化 + 错误恢复 + Frontend::Parse + 位置换算 + `als --check` + `als --gen-stubs` + 文档注释 SPEC | ALang 全量绿 + CLI 输出/退出码零变化；`--check` 对故意错误产出多条 JSON 诊断 |
| M2 | 生命周期、文本同步、publishDiagnostics、documentSymbol、workspaceSymbol、foldingRange、selectionRange、语义 token（词法）、formatter（全量+range）、stub/manifest 索引 | 一致性测试过；TIDE 侧诊断/格式化/大纲/着色/折叠联测 |
| M3 | 工作区索引、definition、references、documentHighlight、rename/prepareRename | 跨文件导航/重命名一致性测试 |
| M4 | hover（注解+推断+`#`文档）、completion（作用域/成员/import/类型注解/关键字/片段+启发式排序）、signatureHelp | 真实项目验证 |
| M5 | 分析模式推断类型、inlayHints、语义 token（语义分类）、codeAction/quick-fix | 类型与编译器一致；quick-fix 可应用 |
| M6 | call/type hierarchy、watcher、增量同步、性能、三平台、持久索引（可选） | 性能预算 + 三平台绿 |

**formatter 规范**（M2 定稿并写入 SPEC）：4 空格缩进、`{` 同行、二元运算两侧
空格、逗号后空格、保留注释与空行、不重排长行、不做引号归一；幂等 + 注释
保留为红线；range 格式化同一里程碑内交付。

## 5. 位置模型

AST/诊断列为字节偏移；LSP 0-based character 按 `positionEncodings =
["utf-8", "utf-16"]` 协商（优先 utf-8 = 字节列直接可用）。CRLF 行尾、tab 按
1 列计。UTF-16 模式做 UTF-8↔UTF-16 换算（`lang/common/utf8.h` 单一解码源）。

## 6. 测试与验收

- M1 门禁：全量测试 + CLI 黄金输出对比（每批容器化提交后必跑）。
- C++ UT：JSON-RPC 分帧、位置换算、索引、错误恢复、formatter 幂等/注释保留。
- `tests/lsp/` 一致性 harness（ALang 编写）：真实 stdio 拉起 als，脚本化
  JSON-RPC 断言；语料 = stdlib + tests 故意错误 + 跨文件夹具。
- 鲁棒性：截断帧/非法 JSON/超长行/深层嵌套（AL_PARSE_DEPTH）/非法 UTF-8/
  超大文件/循环 import。
- 三平台（POSIX/Windows）；性能预算：1k 行诊断 <50ms、10k 行 <200ms、
  stdlib 索引 <1s、内存 <200MB。

## 7. 风险

| 风险 | 缓解 |
|---|---|
| 容器化回归解释器 | 分三批独立提交；CLI 行为零变化硬门禁 |
| 错误恢复质量 | stdlib/tests 语料回归 + 故意错误夹具 |
| 类型分析与 codegen 耦合 | 分析模式隔离，不动 codegen |
| 原生模块元数据缺失 | stub 首版名称/arity 级；元数据 API 分批补 |
| Windows 差异 | 每里程碑双平台验证 |
