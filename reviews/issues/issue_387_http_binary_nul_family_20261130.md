# Issue #387: [http·高] 二进制体 NUL 截断家族；Cookie/Set-Cookie 头丢失；req["path"] 含 query

- **分类**: http 模块（数据保真与契约）
- **风险**: 高（PNG 在第 8 字节被截断且 200 短体；bytes 响应体发空；Cookie 永远读不到；带 query 请求 404）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-03，提交 `e029a5ba`）

## 家族清单

1. staticFile 读全文件后 `MakeString(ok ? body.c_str() : "Not Found")`：二进制在首个 NUL 截断（响应 dict 构造一次 + libhv 拷贝再一次）。handler 返回 dict 的 `body` 只读 STRING 槽：bytes 体被忽略发空体。client 响应 body、chunk 回调同型截断。模块无任何 MakeBytes/bytes 槽消费路径。
2. libhv 解析器把 Cookie/Set-Cookie 移出 headers 进 cookies 结构，适配器只拷 headers → `req.headers["Cookie"]`/`r.headers["Set-Cookie"]` 永远缺失；重复 Set-Cookie 也只可能保留一条；头名大小写保留原样（大小写敏感键）。
3. `req["path"]` 含 query（libhv path 字段带 `?query`）：SPEC 路由配方按精确 path 匹配即 404；请求 dict 无独立 query 键。

## 修复方向

模块接入 bytes 槽（MakeBytes 响应体/handler bytes 体/client bytes()）；Cookie 头显式透传（或从 cookies 结构拼回 headers）；path 剥 query 并提供 query 键。守卫：二进制 staticFile 字节等长、handler bytes 体回显、Set-Cookie 往返、带 query 路由 200。

## 修复记录（2026-12-03）

1. **二进制体 bytes 槽贯通（项 1）**：staticFile 响应 dict 的 body 改 `MakeBytes`（整文件字节）；handler 返回 dict 的 body 接受 LANG_SLOT_BYTES 并按长度直发（`HttpHvRespondRequest` 增加 bodyLen 参数，NUL 不再截断）；`http.post` 请求体接受 bytes（对齐 `http.request` 契约）；流式 chunkCb 的 chunk 改 bytes（`MakeBytes(chunk.data(), size)`）。流式部分 Response 的 `.bytes()` 本就持有原始字节，不受影响。SPEC 同步：chunkCb 签名 `chunk: bytes`（SPEC_zh.md 客户端函数总览与 http.post 两处）。
2. **Cookie/Set-Cookie 透传（项 2）**：libhv HTTP/1 解析器把 Cookie/Set-Cookie 移入 cookies 结构（Http1Parser::handle_header），适配器补两处重建——服务端队列请求从 `hvReq->cookies` 拼 "Cookie" 头；客户端响应从 `resp->cookies`/流式 `res->cookies` 以 `dump()` 拼回 "Set-Cookie" 头。dict 形态下多条 Set-Cookie 保留最后一条（票据记录 dict 键唯一性限制）。
3. **path/query 拆分（项 3）**：`req["path"]` 剥离 `?` 后内容，新增 `req["query"]` 键（原始未解码）；路由按精确 path 匹配不再 404。

既有测试适配（契约有意变更，SPEC 已同步）：6 个 chunkCb 测试在 chunk 边界 `str(c)` 转换后按原断言累积/比较；test_http_post_streaming_stale_wake_reuse 的迭代号解析改从 `req["query"]` 取（原依赖 path 含 query 的缺陷行为）。
守卫：`tests/http/test_http_binary_and_cookies.al`（staticFile 二进制字节等长往返 / handler bytes 体回显 / Cookie 到达 handler / 原始 socket 服务发 Set-Cookie 到 client dict / path-query 拆分）。A/B：旧码 staticFile 第 8 字节即断。回归：`--only http` 48/48 ×4 轮全绿；`--only http --spec` 两轮全绿（首跑单 worker 轮 SPEC delay-server 重启竞态 flake 一次，复跑不复现，与本票无关）。提交树 worktree 全量构建通过。
