# tofix_issue_550 — signatureHelp 的 stub 解析限定与参数名优先（#550）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-22 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_550_lsp_signature_stub_container_20261222.md`

## 根因

signatureHelp 对 stub 函数按裸名取首个命中。path、uuid、json 等多个模块都导出名为
`parse` 的函数，服务器命中了 argNames 为空的 `path.parse` 或 `uuid.parse`，模块限定调用
返回错误签名（参数缺失、标签退化为无参形式）；结果取决于 manifest 生成时的目录遍历顺序，
跨机器不确定。本轮新增 uuid 模块改变了清单顺序，守卫转红，暴露出解析本身的缺陷。

## 修复内容

`lang/lsp/features/signature.cc`：

1. 调用上下文捕获接收者标识（`mod.fn(` 的 mod），经文档的 import 绑定解析出模块名后，
   stub 命中优先按 `containerName == 模块名` 过滤（与 hover/completion 的成员解析一致）。
2. 裸名回退在同名候选中优先选择携带参数名的条目：首个有 argNames 的条目胜出，全部无名时
   退回首个命中。清单顺序不再影响签名质量。

## 守卫

`tests/lsp/test_lsp_signature.al`（审计方守卫，未改动）。

## 验证记录（macOS arm64，release 构建，2026-12-22）

- 守卫直跑 PASS；最小化探针（`import json; j = json.parse("{}")`）返回
  `fn parse(text, jsonc)` 带两个参数标签。
- lsp 类目 20 用例 `--fresh` 7 轮 0 失败。

## 审计方验收记录（2026-12-30）

守卫 `tests/lsp/test_lsp_signature.al` 直跑通过；验收标准逐条满足。
