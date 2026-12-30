# tofix_issue_528 — handler req["body"] 首个 NUL 截断二进制请求体

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-20 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_528_http_handler_body_nul_20261219.md`

## 取证结论（根因修正）

守卫观测到的截断主链在**客户端发送侧**而非单内点名的 handler 字典构建：隔离探针
（原始 socket 客户端按字节发送同一载荷 vs `http.post` 客户端，同一 handler 服务）
实测 RAW-CLIENT len=11、POST-CLIENT len=2——服务端解析（libhv `on_body` 按 length
追加）与队列字典均未截断。客户端 `http.post` 的 str 体以 `strlen` 取长度
（`http_adapter.cc` post 参数装配），首个 NUL 即截断；`LangSlot` 自 #283 起携带
`strLen`，长度感知读取一直可用。单内点名的 handler 侧 `BuildRequestDict` 确实也存在
同形截断（`MkStr(api, body)` 走 strlen）——两处都在本单修复面内。

## 修复（`modules/http/`）

1. `http_adapter.cc` post 参数装配：str 体改 `LangSlotStrLen`（与 bytes 体分支对齐，
   fs/socket 写路径同款访问器）。
2. `http_adapter.cc` `BuildRequestDict`：body 值改带长度的 `MakeString(body, len)`；
   新增 `HttpHvRequestBodyLen`（`http_hv.cc/.h`）返回 `req->body.size()`。
3. `http_adapter.cc` `stream.write`：payload 长度改 `LangSlotStrLen`（同族面）。

## 守卫

`tests/http/test_http_req_body_nul.al`（审计方守卫，未改动）：11 字节
`up\0load\0end` 经 `http.post` 往返，handler 断言 `len==11` 且尾部保留。

## 验证记录（macOS arm64，release 构建，2026-12-20）

- 修复前守卫 RED（len=2）；修复后 PASS。
- 隔离探针：原始 socket 客户端 len=11（服务端解析面在修复前后均正确），
  `http.post` 客户端修复前 len=2、修复后 len=11。
- http 类目聚焦套件 `--fresh` 六轮全绿（61/61）。

## 待审计方

- 两台远端主机的 http 类目复跑在修复批次 bundle 验证轮执行。

## 审计方验收记录（2026-12-30）

审计方守卫 `tests/http/test_http_req_body_nul.al` 直跑通过。
