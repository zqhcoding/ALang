# tofix_issue_274: lsp_client 测试助手 Content-Length 按字节计长

- **对应 issue**: `issue_274_lsp_client_content_length_codepoints_20261107.md`
- **状态**: resolved（2026-11-11 审计方验收通过）
- **修复提交**: `671645e5` test(lsp): frame Content-Length by byte length in the client helper
- **日期**: 2026-11-08

## 根因

`tests/lsp/lsp_client.al` 的 req/notify 用 `body.len`（码点数，§9.2）构造
Content-Length，而 LSP 的传输契约按字节数计长。结果是 CJK 载荷的帧长报成 4，
实际是 12 字节：服务端只读 4 字节就截断，剩下的字节污染下一帧。
套件里的用例全是 ASCII，服务端的多字节路径完全没有覆盖。

## 修复内容（tests/lsp/）

1. 助手的两处 `body.len` 改为 `body.byteLen`。读侧的 tryParseFrame 本来就按字节读，
   不动；
2. `test_lsp_cjk_frame.al` 从手工构造字节帧迁回助手的 `req`/`notify` 通道，
   didOpen 诊断、CJK 增量 splice、documentSymbol 三个断言不变。助手修复之后，
   这个守卫直接验证 req/notify 链路。

## 验证

- `tests/lsp/test_lsp_cjk_frame.al` 走助手通道 rc=0（CJK didOpen 诊断、增量
  splice、documentSymbol 全部通过）；
- lsp 聚焦回归：diagnostics、completion、hover、incremental、symbols、semantic
  全部 PASS。此前受 #275 修复影响的 completion fixture 也一并稳定下来。

## 审计方验收（2026-11-11）

- `tests/lsp/test_lsp_cjk_frame.al` 走助手的 req/notify 通道直接运行 rc=0，CJK
  didOpen 诊断、增量 splice、documentSymbol 三个断言全部通过。帧长修正之后，
  CJK 载荷按 Content-Length 的字节计长一直送到服务端；
- 代码审读：req/notify 两处由 `.len` 改为 `.byteLen`；读侧的 tryParseFrame 本来就
  按字节读，没有改动。diff 只涉及 tests/lsp/ 下两个文件，属于测试资产改动，不影响实现；
- lsp 聚焦回归 20/20 全部通过（包括 11-10 审计方审计之后的两个 watcher 修复提交）。
