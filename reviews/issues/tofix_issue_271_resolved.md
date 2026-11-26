# tofix_issue_240 — 关闭带活跃已接受连接的监听端时 UAF 崩溃

- **状态**: tofix（2026-11-02 修复入库，待蓝军验收）
- **登记日期**: 2026-11-02
- **关联**: `issue_240_socket_listener_teardown_uaf_20261102.md`；守卫 `tests/socket/test_socket_listener_close_active.al`

## 定案

`OnTcpAcceptEvent` 为每个已接受 client fd 注册 watcher 时以**监听端的
SocketContext** 作回调 user-data；`TearDownListenerCtx`（`udpClose(监听句柄)`
与 VM 关停清扫共用）只 Unwatch 监听 fd 后即释放该 ctx——client fd 的
watcher 仍 armed，下一轮事件分发 `OnClientReadEvent` 解引用已释放内存
（取 `listenerCtx->langApi`）。fire-and-forget 监听 + 回显后立即关监听
≈1/5 SIGSEGV（6 轮 2 崩），与 SPEC §12.3.2 背书的收尾形态冲突。

## 修复

`modules/socket/socket_adapter.cc`：client watcher 的 user-data 改为
**LangModuleApi 句柄本身**（VM 所有、生命周期覆盖全部 watcher；原代码解引用
listener ctx 的唯一目的就是取这个指针）——`OnClientReadEvent` 直接按
`LangModuleApi *` 消费 ctxVoid，`OnTcpAcceptEvent` 注册时传 `api`。监听端
teardown 与已接受连接的回显彻底解耦：关监听后存量连接继续回显直至关闭，
UAF 由构造消除，无需引用计数机制。

## 验证

- 守卫：30 轮「监听 → 协程客户端 connect/send/recv 回显 → 立即关监听」
  竞态形态循环，断言每轮回显正确且进程存活（release + ASan 双构建通过；
  ASan 下无 UAF 报告）；
- `bash tests/run.sh --only socket --fresh` 双轮 22 用例全绿。
