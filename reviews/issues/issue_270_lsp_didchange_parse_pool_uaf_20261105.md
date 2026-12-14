#270 — [lsp/高] didChange 后旧 parse 仍存活：Analyze 的移动赋值触发 ~Parser 清空 AST 池，连带释放新建 AST，索引遍历读到已释放内存（Linux 下 SIGSEGV）

> 编号注记：原登记时误用 #266（该号已属 FULL 门 key_member RC 级联工单），
> 2026-11-07 审计方记录统一重新编号为 #270；内容与证据不变。

- **类别**: LSP 服务端 / 前端 AST 池生命周期（违反 frontend.h 同一时刻至多一个 ParseOutcome 存活的契约）
- **风险**: 高（真实检测器命中的堆 UAF：没有 ASan 时表现为静默 SIGSEGV；LSP 常规
  编辑-重解析路径即可触发，Linux release 实测确定性崩溃）
- **日期**: 2026-11-05
- **状态**: resolved（2026-11-07 审计方验收通过：守卫 test_lsp_change_reparse_pool_lifetime.al 在 lsp 聚焦轮 19/19 跑 3 遍全绿；Change 与 Analyze 两处 Close 的不变式复核无回归）


## 观测行为（实测）

Linux 构建主机（gcc release）跑 `tests/lsp/test_lsp_formatter.al`：

- 第二个 didChange（v3）后 `publishDiagnostics` 5s 预算超时（断言在
  lsp_client.waitNotification），后续对服务端的写报 broken pipe；
- 探针直接取子进程退出码：SERVER-EXIT: 139（SIGSEGV），且第三个
  didChange 后 6s 内客户端零消息；
- ASan（-A 构建）3/3 确定性命中：

```
ERROR: AddressSanitizer: heap-use-after-free ... READ of size 4
  #0 lang::lsp::CollectModuleSymbolRecords(...) lang/lsp/features/symbols.cc:223
  #1 lang::lsp::WorkspaceIndex::RebuildOpenDocuments(...) lang/lsp/index.cc:198
  #2 lang::lsp::LspServer::FlushDueDiagnostics() lang/lsp/server.cc:151
freed by:
  lang::parser::ClearStmtPool() lang/c/parser/ast_node.cc:261
  <- lang::parser::Parser::~Parser() lang/c/parser/parser.cc:48
  <- ParseOutcome::operator=(ParseOutcome&&) lang/lsp/frontend.h:42
  <- lang::lsp::DocumentStore::Analyze(...) lang/lsp/document.cc:179
previously allocated by:
  lang::parser::NewStmt() <- MakeModuleStmt <- Parser::ParseModule（更早一次 ParseText）
```

- mac（clang release）同一代码不崩，可能是竞态窗口或分配器差异。与词法器修复无关
  （回退 lexer 修复后同样失败）。

## 根因（已定位）

`DocumentStore::Change()`（document.cc）标记 `analyzed=false`，但保留旧
parse 存活。`Analyze()` 的 `ReleaseParse()` 只关闭 analyzed 文档的 parse，
该文档的旧 `ParseOutcome` 被漏掉。随后 `doc->parse = ParseText(...)` 的移动
赋值发生在新 parse 已从全局 AST 池分配之后，于是开始析构旧 Parser：`~Parser`
执行 `ClearStmtPool()`，整个 gStmtPool 连同新建 AST 一起被释放。
`FlushDueDiagnostics` 紧接着的 `RebuildOpenDocuments` 调用
`CollectModuleSymbolRecords`，遍历该文档已释放的 `parse.module`，产生 UAF。
frontend.h 头注「同一时刻至多一个 ParseOutcome 存活」的契约被 Change() 打破。

## 修复

`lang/lsp/document.cc` 两处（语义：analyzed==false 的文档不得持有存活
parse）：

1. `Change()`：标记未分析的同时 `parse.Close()`（与 `Open()` 对齐）；
2. `Analyze()`：ParseText 之前先防御性调用 `doc->parse.Close()`，保证移动赋值
   永远不会在新 parse 分配后触发会清空 AST 池的析构。

## 复现命令

```
output/bin/al tests/lsp/test_lsp_formatter.al        # 修复前 Linux 确定性超时+服务端 SIGSEGV
output/bin/al tests/lsp/test_lsp_change_reparse_pool_lifetime.al
# 修复前：Linux rc=1（publishDiagnostics 超时 / SERVER-EXIT 139）
# 修复后：rc=0，"PASS: lsp change reparse pool lifetime"（全平台）
```
