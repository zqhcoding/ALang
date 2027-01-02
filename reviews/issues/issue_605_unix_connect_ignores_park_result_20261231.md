# issue_605: socket.unixConnect 丢弃停泊结果，协程上下文之外调用时静默返回空值

- **类别**: 标准库 / socket（`modules/socket/socket_adapter.cc` 的 `SocketUnixConnect`）
- **风险**: 低中（在没有协程帧的上下文里调用 `socket.unixConnect` 时，停泊没有发生，函数静默返回空值，连接上下文与套接字
  泄漏；同族的 `socket.tcpConnect` 已经处理这一情形）
- **日期**: 2026-12-31
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-31 开发方审读发现并修复，待审计方验收）

## 现象与根因

`SocketUnixConnect` 以 `(void)` 丢弃 `SocketPark` 的状态与 `resumed` 结果。`SocketPark` 在没有协程帧时返回 `LANG_OK` 且
`resumed == LANG_RESUMED`，什么也没有停泊；TCP 连接路径对这一结果取消连接、释放所有者引用并抛出带类型的 `OSError`，Unix
连接路径直接返回空值，`cancelled` 仍为 0，完成回调 `OnTcpConnectReady` 随后为没有人恢复的上下文登记文件描述符监视。

## 修复内容

`SocketUnixConnect` 按 TCP 连接路径的同一形态处理停泊结果：停泊未发生时取消连接、撤销定时器、释放上下文并抛出
`OSError: unixConnect requires a coroutine context`；嵌套原调用拒绝停泊的状态留给调用边界抛出待决错误。对调用结果的
`(void)` 强制转换一并移除。

## 复现测试用例

无独立的仓库内守卫：该路径要求在没有协程帧的上下文里调用，ALang 脚本的顶层代码运行在主协程内，无法构造。修复与
`socket.tcpConnect` 的既有处理逐行对称，`tests/socket` 类目作为回归覆盖。

## 验收标准

`tests/socket` 类目在三个平台上通过；代码审读确认两条连接路径的停泊处理一致。
