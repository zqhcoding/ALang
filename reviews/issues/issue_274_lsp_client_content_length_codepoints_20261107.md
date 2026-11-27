#274 — [tests/lsp·低] lsp_client 测试助手 Content-Length 按码点计数：多字节载荷帧错位，LSP 全套件零非 ASCII 覆盖（服务端多字节正确性未被套件验证）

- **分类**: 测试资产缺陷 + 覆盖缺口。不是解释器或服务端缺陷，服务端已经字节级探针验证正确。
- **风险**: 低-中（测试基建）。任何含非 ASCII 字符的载荷（CJK 注释或字符串，中文代码库的常态）
  经助手发送都会得到 `als: protocol error: invalid JSON near: …`；套件全部用例为 ASCII，
  服务端多字节路径零覆盖
- **日期**: 2026-11-07（审计方 LSP 边界探针发现）
- **状态**: resolved（2026-11-11 审计方验收通过）。`671645e5` 把助手计长改为 byteLen，CJK 守卫迁回
  req/notify 通道直跑 rc=0，见 tofix_issue_274_resolved.md

## 观测行为（实测，macOS arm64 release）

- `tests/lsp/lsp_client.al` 的帧构造写成 `"Content-Length: " + str(body.len)`。
  ALang 字符串 `.len` 返回的是码点数（§9.2），而 LSP 的 Content-Length 契约要求
  字节数；
- CJK 载荷（`"中文中文"` 4 码点/12 字节）帧长报 4，服务端按 4 字节截断，得到
  `als: protocol error: invalid JSON near: s = "中文中文"\nt =`（剩余字节污染
  下一帧解析）；
- 改用 `.byteLen` 计长的字节级修正探针直发同一载荷：didOpen 诊断正常、CJK 增量
  splice（字节列 19）正常、documentSymbol 正常。服务端多字节处理正确。

## 源码证据

- `tests/lsp/lsp_client.al:54/60`（req/notify 两处 `body.len`）；
- SPEC 引用：§9.2（`.len` 码点语义 / `.byteLen` 字节语义）、LSP 基础传输
  协议（Content-Length = octet count）。

## 复现测试用例

- `tests/lsp/test_lsp_cjk_frame.al`（已提交进仓库并 PASS）：以 `.byteLen` 手工计长
  绕开助手缺陷，固定验证服务端 CJK didOpen/增量 splice/documentSymbol 的正确性；
  助手修复后可改走 `req/notify` 通道。

```
output/bin/al tests/lsp/test_lsp_cjk_frame.al   # rc=0（字节级修正帧）
# 助手缺陷复现：任一 CJK 载荷经 lsp_client.req/notify 即服务端 protocol error
```

## 处置方向

- 助手两处 `body.len` 改为 `body.byteLen`（读取路径上 `tryParseFrame` 的长度解析不受
  影响，它按字节读，已是正确语义）；
- 随后把 `test_lsp_cjk_frame.al` 迁回 `req/notify` 通道，并补一条 CJK 增量
  同步用例（多字节边界编辑）。
