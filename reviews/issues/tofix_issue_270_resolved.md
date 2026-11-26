# tofix_issue_270 — didChange 保活旧 parse → Analyze 清池析构连带释放新建 AST（Linux SIGSEGV）

- **状态**: tofix（2026-11-05 修复已合入仓库，待蓝军验收）
- **登记日期**: 2026-11-05
- **关联**: `issue_270_lsp_didchange_parse_pool_uaf_20261105.md`；守卫
  `tests/lsp/test_lsp_change_reparse_pool_lifetime.al`（单据原号 #266，
  2026-11-07 编号归一时重编为 #270）

## 根因（ASan 证据链）

`Change()` 标记 `analyzed=false` 却保留旧 `ParseOutcome` 存活；
`Analyze()` 的 `ReleaseParse()` 只回收 analyzed 文档，旧 parse 漏网；
`doc->parse = ParseText(...)` 移动赋值在新 parse 已入池后析构旧 Parser，
`~Parser` 的 `ClearStmtPool()` 把全局池（含新建 AST）整体释放；随后
`RebuildOpenDocuments → CollectModuleSymbolRecords` 遍历已释放 AST → UAF
（symbols.cc:223 读 4 字节）。Linux release 下表现为服务端 SIGSEGV（139），
客户端先 publishDiagnostics 超时、后 broken pipe；macOS 上因分配器/时序差异未显示出来。

## 修复

`lang/lsp/document.cc`：

1. `Change()`：置 `analyzed=false` 前先 `parse.Close()`（对齐 `Open()`）；
2. `Analyze()`：`ParseText` 前防御性执行 `doc->parse.Close()`。不变式
   「未分析文档不持有存活 parse」在唯一分析入口强制执行，覆盖所有调用方。

守卫：两轮完整 didChange→重发布→formatting/rangeFormatting 循环（即崩溃
形态），断言服务端全程应答且干净退出。

## 验证

- ASan（Linux -A 构建）修复前 3/3 UAF → 修复后守卫直跑干净（需重验）。
- mac release：守卫 rc=0；lsp 类目双轮全绿；clang-format clean。
