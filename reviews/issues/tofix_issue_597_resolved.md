# tofix_issue_597 — TLS 服务端夹具改名，不再被套件当作用例执行（#597）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_597_tls_server_fixture_run_as_test_20261230.md`

## 修复内容

`tests/http/test_tls_server_child.al` 改名为 `tests/http/tls_server_child.al`，`tests/http/test_tls_verify.al` 的引用同步。

## 验证记录

macOS 构建主机上 `test_tls_verify.al` 连续 3 次通过；`tests/http` 类目各模式轮的结果见本单末尾的验证记录。

## 审计方验收记录（2027-01-02）

TLS 服务端夹具已改名为 `test_tls_server_child.al`，套件不再把它当作独立用例执行（三平台本轮的运行记录里它出现 0 次）；
`tests/http/test_tls_verify.al` 在三平台套件运行的每一轮通过。
