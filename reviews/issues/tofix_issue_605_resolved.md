# tofix_issue_605 — socket.unixConnect 按停泊结果处理协程上下文之外的调用（#605）

- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-31 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_605_unix_connect_ignores_park_result_20261231.md`

## 修复内容

`modules/socket/socket_adapter.cc` 的 `SocketUnixConnect`：读取 `SocketPark` 的状态与 `resumed`，停泊未发生时取消连接、撤销
定时器、释放上下文并抛出 `OSError`，与 `SocketTcpConnect` 一致；移除对停泊结果的 `(void)` 转换。

## 守卫

`tests/socket` 类目（回归覆盖）；该路径无法在 ALang 脚本内构造独立守卫。

## 验证记录（2026-12-31）

- macOS arm64：`tests/socket` 类目四轮（默认、单 worker、强制并行、stress）通过。

## 审计方验收记录（2027-01-02）

修复经代码审读确认：`SocketUnixConnect` 按停泊结果处理协程上下文之外的调用，与 `SocketTcpConnect` 一致，`(void)` 转换已移除。
`tests/socket` 类目在三平台全量套件运行的每一轮通过。该路径无法构造确定性守卫，按类目回归覆盖验收。
