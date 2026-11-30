# Issue #387: [http·高] 二进制体 NUL 截断家族；Cookie/Set-Cookie 头丢失；req["path"] 含 query

- **分类**: http 模块（数据保真与契约）
- **风险**: 高（PNG 在第 8 字节被截断且 200 短体；bytes 响应体发空；Cookie 永远读不到；带 query 请求 404）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码确证 staticFile 截断点；P1 批次）

## 家族清单

1. staticFile 读全文件后 `MakeString(ok ? body.c_str() : "Not Found")`：二进制在首个 NUL 截断（响应 dict 构造一次 + libhv 拷贝再一次）。handler 返回 dict 的 `body` 只读 STRING 槽：bytes 体被忽略发空体。client 响应 body、chunk 回调同型截断。模块无任何 MakeBytes/bytes 槽消费路径。
2. libhv 解析器把 Cookie/Set-Cookie 移出 headers 进 cookies 结构，适配器只拷 headers → `req.headers["Cookie"]`/`r.headers["Set-Cookie"]` 永远缺失；重复 Set-Cookie 也只可能保留一条；头名大小写保留原样（大小写敏感键）。
3. `req["path"]` 含 query（libhv path 字段带 `?query`）：SPEC 路由配方按精确 path 匹配即 404；请求 dict 无独立 query 键。

## 修复方向

模块接入 bytes 槽（MakeBytes 响应体/handler bytes 体/client bytes()）；Cookie 头显式透传（或从 cookies 结构拼回 headers）；path 剥 query 并提供 query 键。守卫：二进制 staticFile 字节等长、handler bytes 体回显、Set-Cookie 往返、带 query 路由 200。
