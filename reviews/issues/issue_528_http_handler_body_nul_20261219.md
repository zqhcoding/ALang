# Issue #528: [http·中高] handler 模式 req["body"] 在首个 NUL 字节截断二进制请求体

- 类别：http 服务端
- 风险：中高（二进制上传在 handler 侧不可见真实载荷；wire/client/staticFile 路径已修，此为同族残留）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-20 开发方修复完成，待审计方验收；修复记录见 reviews/issues/tofix_issue_528.md）

## 现象（实测，macOS arm64 release）

客户端 `http.post(url, "up" + chr(0) + "load" + chr(0) + "end")`（11 字节，线上完整——raw socket 服务抓包 Content-Length=11 与线上字节数一致）：

- handler 内 `req["body"]` → `{"type":"str","len":"2"}`——只有 "up"。
- 响应路径与 staticFile 已按 #387 家族修复（实测逐字节保真），唯独 handler 请求字典的 body 构造仍走 c_str 截断。

## 复现测试用例

`tests/http/test_http_req_body_nul.al`（守卫已写入仓库，当前 RED：`handler saw a truncated body: len=2`）。

## SPEC 引用

§15（http：请求体长度承载契约；#387 修复后 SPEC 已把 .body/线上路径改写为长度承载，handler 侧漏改）。

## 源码证据

`modules/http/http_adapter.cc` handler 请求字典组装的 body 字段（MakeString(c_str) 形状）。

## 影响

二进制上传（protobuf/图片/带 NUL 的自定义协议）在 handler 内截断，下游无法感知。

## 修复方向

请求字典 body 字段改长度承载构造（对齐 #387 的响应侧修复与 §22.6 ABI 的 (data, len) 契约）。
