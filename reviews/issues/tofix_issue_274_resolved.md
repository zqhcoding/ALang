# tofix_issue_274 — lsp_client 测试助手 Content-Length 按字节计长

- **对应 issue**: `issue_274_lsp_client_content_length_codepoints_20261107.md`
- **状态**: **resolved（2026-11-11 蓝军验收通过）**
- **修复提交**: `671645e5` test(lsp): frame Content-Length by byte length in the client helper
- **日期**: 2026-11-08

## 根因

`tests/lsp/lsp_client.al` 的 req/notify 以 `body.len`（码点数，§9.2）构造
Content-Length，而 LSP 传输契约按**字节数**计——CJK 载荷帧长报 4（实际 12
字节），服务端按 4 字节截断、剩余字节污染下一帧；套件全部 ASCII，服务端
多字节路径零覆盖。

## 修复内容（tests/lsp/）

1. 助手两处 `body.len` → `body.byteLen`（读侧 tryParseFrame 本就按字节读，
   不动）；
2. `test_lsp_cjk_frame.al` 从手工字节帧迁回助手 `req`/`notify` 通道（didOpen
   诊断 / CJK 增量 splice / documentSymbol 三断言不变）——助手修复后守卫
   直接验证 req/notify 链路。

## 验证

- `tests/lsp/test_lsp_cjk_frame.al` 经助手通道 rc=0（CJK didOpen 诊断、增量
  splice、documentSymbol 全过）；
- lsp 聚焦回归：diagnostics / completion / hover / incremental / symbols /
  semantic 全 PASS（此前被 #275 修复波及的 completion fixture 一并落定）。

## 蓝军验收（2026-11-11）

- `tests/lsp/test_lsp_cjk_frame.al` 经助手 req/notify 通道直跑 rc=0（CJK
  didOpen 诊断 / 增量 splice / documentSymbol 三断言全过）——帧长修正后
  CJK 载荷经 Content-Length 字节计长链路直达服务端；
- 代码审读：req/notify 两处 `.len` → `.byteLen`，读侧 tryParseFrame 本按
  字节读未动；diff 仅 tests/lsp/ 两文件，测试资产改动无实现面风险；
- lsp 聚焦回归 20/20 全绿（含 11-10 蓝军审计后的 watcher 修复两提交）。
