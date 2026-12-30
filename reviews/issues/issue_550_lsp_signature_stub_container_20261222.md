# Issue #550: [lsp·中] signatureHelp 按裸名取首个 stub 命中，签名随清单模块顺序漂移

- 类别：lsp（signatureHelp 的 stub 解析）
- 风险：中（模块限定调用返回错误签名：参数缺失、标签退化为 `fn parse(...)`；
  结果取决于 manifest 生成时的目录遍历顺序，跨机器不确定）
- 日期：2026-12-22
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-22 开发方修复完成，待审计方验收）

## 现象（实测，macOS arm64 与 Linux x86_64 同样失败）

`tests/lsp/test_lsp_signature.al` 第 139 行（"module fn has parameters"）
失败。signatureHelp 对 `json.parse("{}")` 返回
`{"label":"fn parse(...)","parameters":[]}`，期望 `fn parse(text, jsonc)`
带两个参数。两平台的 stub 清单内容一致（modules.json 里 json.parse 携带
`argNames: ["text","jsonc"]`），差异只在清单条目顺序：path、uuid、json 等
多个模块都导出名为 `parse` 的函数，服务器按裸名取第一个命中——命中了
argNames 为空的 `path.parse`（Linux）或 `uuid.parse`（macOS）。

该守卫此前通过依赖清单顺序恰好让 json.parse 排在最前；本轮新增 uuid 模块
（digest/uuid/random 批次）改变了顺序，守卫转红，暴露出解析本身的缺陷。
测试夹具的调用没有对应 import 语句，模块限定解析无从取得容器名，属于
裸名回退路径。

## 修复

`lang/lsp/features/signature.cc`：

1. 调用上下文捕获接收者标识（`mod.fn(` 的 mod），经文档的 import 绑定解析出
   模块名后，stub 命中优先按 `containerName == 模块名` 过滤（与 hover/
   completion 的成员解析一致）。
2. 裸名回退在同名候选中优先选择携带参数名的条目：首个有 argNames 的条目
   胜出，全部无名时退回首个命中。清单顺序不再影响签名质量。

## 守卫

`tests/lsp/test_lsp_signature.al`（审计方守卫，未改动）：修复前 macOS 与
Linux 均在第 139 行失败；修复后直跑 PASS。

## 验证记录（macOS arm64，release 构建，2026-12-22）

- 守卫直跑 PASS；最小化探针（`import json; j = json.parse("{}")`）返回
  `fn parse(text, jsonc)` 带两个参数标签。
- lsp 类目 20 用例 `--fresh` 7 轮 0 失败。
