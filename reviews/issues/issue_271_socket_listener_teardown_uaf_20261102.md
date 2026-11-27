# Issue #240: [socket/内存安全] 关闭带活跃已接受连接的监听端时 UAF 崩溃

- 类目：socket / 内存安全（use-after-free）
- 风险：高。fire-and-forget（创建后丢弃句柄、让监听持续运行）的监听方式是 SPEC 推荐的形态，回显之后立即关闭监听就可能触发本崩溃。
- 日期：2026-11-02
- 状态: resolved。2026-11-07 审计方验收通过：守卫 test_socket_listener_close_active.al 在 socket 聚焦运行中 25/25，连续 4 轮全绿；LangModuleApi 句柄化解耦复核无回归。


## 现象（实测）

监听端用 `tcpListen` 建立，客户端完成连接、回显、关闭之后，立刻调用 `udpClose(srv)`
关闭监听端，约 1/5 的概率出现 SIGSEGV，崩溃点在 `OnClientReadEvent`（事件分发时
解引用监听端的 ctx）。

## 复现命令（临时目录内，任意 127.0.0.1 高位端口）

```bash
# scratch/listener.al —— fire-and-forget 监听 + 回显
#   srv = socket.tcpListen("127.0.0.1", <port>)
#   循环 accept → echo → close
# scratch/client.al —— connect / send / recv / close
# 终端 1: al scratch/listener.al &  终端 2: al scratch/client.al
# 客户端退出后立即: al --code 'import socket ... udpClose(<handle>)'
# 重复 ~5 轮观察偶发 SIGSEGV
```

崩溃日志的关键帧如下（日志是现场排查会话的产物，不入库）：
`OnClientReadEvent` 解引用 `listenerCtx->langApi`，故障地址在 `0x4d` 量级，即空槽的偏移。

## 影响

服务收尾路径（stop 之后 close）会偶发进程崩溃。SPEC §12.3.2 允许
「fire-and-forget：裸表达式创建后丢弃句柄，监听持续工作」；本问题正是这种用法下
关闭监听时出现的收尾窗口，与该契约冲突。

## 根因方向

`socket_adapter.cc`：已接受客户端 fd 的事件 watcher 把监听端的 SocketContext
作为回调 user-data 注册（`:1054` 附近）；`TearDownListenerCtx` 在 `udpClose`
时释放这个 ctx（`:173-189`），而客户端 fd 的 watcher 仍处于 armed 状态，下一轮
事件分发的 `OnClientReadEvent` 就解引用了已释放的监听 ctx（`:1020-1022`）。

## 修复方向

为已接受连接的 watcher 引入独立 refcount ctx，或在监听端 teardown 时先解除
全部 client fd watcher 再释放。

## 证据

- 复现脚本临时目录内稳定复现（1/5），对照"无活跃连接直接关监听"不触发。
- 代码定位：`modules/socket/socket_adapter.cc:1020-1022, 1054, 173-189`。
