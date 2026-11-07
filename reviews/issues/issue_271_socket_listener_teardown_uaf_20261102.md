# Issue #240 — [socket/内存安全] 关闭带活跃已接受连接的监听端时 UAF 崩溃

- **类目**：socket / 内存安全（use-after-free）
- **风险**：高（fire-and-forget 监听是 SPEC 背书的推荐形态，回显后立即关监听即可能触发）
- **日期**：2026-11-02
- **状态**: resolved（2026-11-07 蓝军验收通过：守卫 test_socket_listener_close_active.al 于 socket 聚焦 25/25 ×4 全绿；LangModuleApi 句柄化解耦复核无回归）


## 现象（实测）

监听端 `tcpListen` + 客户端连接/回显/关闭后，立刻 `udpClose(srv)` 关闭监听端，
约 1/5 概率 SIGSEGV，崩在 `OnClientReadEvent`（事件分发解引用监听 ctx）。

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

崩溃日志（取证会话产物，不入库）关键帧：
`OnClientReadEvent` → 解引用 `listenerCtx->langApi`，故障地址 `0x4d` 量级（空槽偏移）。

## 影响

服务收尾路径（stop → close）偶发进程崩溃；与 SPEC §12.3.2 的
「fire-and-forget：裸表达式创建后丢弃句柄，监听持续工作」契约冲突的收尾期窗口。

## 根因方向

`socket_adapter.cc`：已接受客户端 fd 的事件 watcher 以**监听端 SocketContext**
作为回调 user-data 注册（`:1054` 附近）；`TearDownListenerCtx` 在 `udpClose`
时释放该 ctx（`:173-189`），但客户端 fd 的 watcher 仍处于 armed 状态，下一轮
事件分发 `OnClientReadEvent` 解引用已释放的监听 ctx（`:1020-1022`）。

## 修复方向

为已接受连接的 watcher 引入独立 refcount ctx，或在监听端 teardown 时先解除
全部 client fd watcher 再释放。

## 证据

- 复现脚本临时目录内稳定复现（1/5），对照"无活跃连接直接关监听"不触发。
- 代码定位：`modules/socket/socket_adapter.cc:1020-1022, 1054, 173-189`。
