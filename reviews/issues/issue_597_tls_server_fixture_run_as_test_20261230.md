# issue_597: TLS 服务端夹具的文件名匹配用例通配，被套件当作用例执行并与真正的用例争用端口

- **类别**: 测试基建（tests/http/test_tls_server_child.al）
- **风险**: 低（`http/test_tls_verify.al` 在快速轮次里因端口被占而判负，全量套件结果不稳定）
- **日期**: 2026-12-30
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方在 macOS 构建主机的全量套件中发现并修复，待审计方验收）

## 现象

macOS 构建主机全量套件的 stress 轮：

```
Running: test_tls_server_child.al ...   (retry after failure)
✗ FAIL
bind: Address already in use
[AL3001] tests/http/test_tls_server_child.al:16:5: OSError: http.server: failed to bind/listen (port in use?)
```

同一轮 `http/test_tls_verify.al` 报 `ssl handshake failed: 1`。两个用例在其他三个模式轮通过。

## 根因

`test_tls_server_child.al` 是 `test_tls_verify.al` 的服务端夹具：在 18443 端口启动一个 10 秒后自行停止的 HTTPS 服务端。
它的文件名匹配套件的 `test_*.al` 通配，每一轮都被当作独立用例执行，每轮占用端口 10 秒（轮次判决文件记录
`VERDICT PASS http/test_tls_server_child.al 10`）。它的字典序在 `test_tls_verify.al` 之前，快速轮次里真正的用例启动自己的
服务端时夹具的服务端仍在运行，绑定失败；上一轮留下的服务端也使夹具本身在下一轮绑定失败。

## 修复内容

夹具改名为 `tls_server_child.al`，不再匹配用例通配，与 `verify_child_timed_waits.al` 等夹具的命名方式一致；
`test_tls_verify.al` 的两处引用同步。

## 复现测试用例

`tests/http/test_tls_verify.al`；夹具 `tests/http/tls_server_child.al`。

## 验收标准

`tests/http` 类目在三个平台上的全部模式轮通过。
