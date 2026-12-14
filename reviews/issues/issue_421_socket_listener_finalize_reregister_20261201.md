# Issue #421: [socket·中] 第二个 tcpListen 触发 `__finalize` 重复注册抛错：RegisterListenerContainer 假设幂等，ABI 实际拒绝重复

- **分类**: 原生模块（socket 监听器注册 × 模块 API 注册契约）
- **风险**: 中（同进程第二个 `tcpListen` 即抛 RuntimeError，fire-and-forget 多监听场景不可用）
- **日期**: 2026-12-01
- **状态**: resolved（2026-12-01，注册收尾到首次建 registry 时；守卫 tests/socket/test_handle_container_semantics.al 第 18 行）

## 现象

`tests/socket/test_handle_container_semantics.al` 第 18 行（同进程第二个 `tcpListen`）：

```
RuntimeError: RegisterObjectMethodN: method already registered: __finalize
    socket.tcpListen("127.0.0.1", 47265)
```

## 根因

`RegisterListenerContainer` 每次监听都对模块命名空间对象执行 `RegisterObjectMethodN("__finalize", SocketListenersFinalize, ...)`，注释声称"Same key upserts, so the repeat registration is idempotent"。而 `ApiRegisterObjectMethodN` 的契约是发现同名方法已存在时抛错（不静默 upsert）。首次监听注册成功后，第二次监听必抛。

## 修复

注册收尾：仅在监听器 registry 属性（`__listeners__`）首次创建时注册命名空间 `__finalize`。后续监听只追加容器，不重复注册。`udpClose` 的 registry 重建保持属性为对象，不触发再注册；VM 关停 sweep 后不再有新注册路径。

## 复现与守卫

`output/bin/al tests/socket/test_handle_container_semantics.al`——缺陷态第 18 行抛错（修复前实测复现），修复态全断言通过。
