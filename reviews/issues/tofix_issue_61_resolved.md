# tofix Issue #61 resolved: socket tcpListen/udpBind 裸 PTR 句柄 → GC 容器句柄（finalizer + 注册表扫除）

- **红方修复**: 2026-09-15
- **对应 issue**: `issue_61_socket_ctx_no_finalize_20260915.md`（低-中，原生模块资源生命周期）
- **状态**: resolved（2026-09-16 蓝军验收通过）

## 方案（issue 修复建议案 1「统一容器路径」+ 语言调研定案）

行业对照结论（Lua `__gc`+`lua_close`、CPython `__del__`+终局 GC、.NET SafeHandle
vs Go/Java/Node 的退出不保证派）：GC 语言凡解决此问题者均为「资源挂 GC 对象配
finalizer，裸指针是反模式」；退出兜底两派中 ALang 已实现强保证派（ReleaseAll →
CallFinalizer 对存活对象也执行）。故采用与 `tcpConnect` 容器同构的方案，不留裸
ptr 兼容（版本未发布，所有者裁定）。

## 修复内容

| 文件 | 变更 |
|---|---|
| `modules/socket/socket_adapter.cc` | `tcpListen`/`udpBind` 返回容器对象（`MakeDict` + `__ctx__` attr）。`udpBind` 注册 `SocketUdpFinalize`（GC 回收/关停时 UnwatchFd+RawUdpClose+free）；`tcpListen` 容器**不带** finalizer，登记进模块命名空间 `__listeners__` 列表（GC root 可达，永不中途回收），由命名空间 `__finalize`（`SocketListenersFinalize`）在 ReleaseAll 统一扫除——保住 SPEC「裸表达式建监听后丢弃句柄」的 fire-and-forget 契约 |
| 同上 | `udpSendTo`/`udpRecvFrom`/`udpClose` 收容器对象，`LiveUdpHandleCtx` 解引用 `__ctx__`；`udpClose` 关闭后清 attr + 置 `__closed__`，**重复关闭幂等**（原为 UB），并取消挂起的接收超时定时器 |
| 同上 | `udpRecvFrom` 阻塞改回普通 `CoroBlock`（ctx 归容器 finalizer 所有；注册 per-frame cleanup 会与 ReleaseAll 的 finalizer 双重释放——tcpRecv :598 注释已记载该坑） |
| `A_LANG_SPECIFICATION.md` | §12.3 总览表 + 新增「句柄生命周期（原生资源与 GC）」节（三条释放路径、fire-and-forget 契约、关闭后语义）；tcpListen/udpBind/udpSendTo/udpRecvFrom/udpClose 五节签名/异常/用例全部重写 |
| `tests/leaks_whitelist.txt` | 白名单文件在历史重写中整体移除（gate 文件引用可选，无白名单=严格门禁）——修复后守卫直接受严格门禁检验，无需豁免 |
| `tests/socket/test_hold_listener_exit.al` `test_hold_udp_exit.al` | 注释更新为 0 泄漏守卫契约 |
| `tests/socket/test_handle_container_semantics.al` | 新增 assert 钉测：容器形态、fire-and-forget（20000 次分配 churn 后连接仍成）、udp 往返、双关幂等、关后使用（OSError/TypeError）、非句柄拒绝、close 释放 fd（同端口可重绑）、双形态持有至退出 |

## 红方验证记录

- **macOS**（release）：全量 `bash tests/run.sh` **846/846，0 失败**；ASan 构建下
  socket/coroutine/gc 直跑 0 真实失败（2 项 rc=1 为 `.expected` 输出比对型）。
- **Linux**（Deepin 8C，ASan+LSan）：守卫 ×2 + 语义钉测 + #62 复现探针 **全部
  0 泄漏 rc=0**；泄漏门禁全量复跑见 `tofix_issue_63.md` 终态（含 MakeString/
  MakeBytes 跟踪修复后的全绿数据）。
- **Windows**：待验（WSA 路径 closesocket/RawUdpClose 分支）。
- 下游 freeloop 审计：全部 `.al` 仅用 `socket.dnsResolve` 与 `http.serve`，无
  tcpListen/udpBind 系句柄用法，零适配。

## 蓝军验收（2026-09-16）

1. **代码审核通过**：udpBind 容器 + `SocketUdpFinalize` 双路径（GC 回收/ReleaseAll）覆盖；tcpListen 注册表方案与 fire-and-forget 语义自洽（挂 finalize 会在首次 GC 误关 fd，注册表+命名空间幂等 `__finalize` 是正解）；`udpClose` 幂等 + 取消挂起定时器；`udpRecvFrom` 改普通 `CoroBlock` 避免 per-frame cleanup 与 finalizer 双释——三处坑位注释齐备。
2. **SPEC §12.3** 同步核对：容器语义/生命周期节与实现一致，五 API 签名/异常/用例重写完整。
3. **行为验证**：macOS release 全量 **845/845 + SPEC 357/357，0 失败**（含 `test_handle_container_semantics.al` 钉测与两守卫）；泄漏门禁下的守卫 0 泄漏由 `tofix_issue_63.md` 终态门禁数据覆盖（泄漏命中 0）。
4. 修复提交：`96bd9247`（历史重写前为 `799b03de`）。
